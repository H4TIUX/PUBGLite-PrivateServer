#include "net/UeBitStream.h"

#include <cstring>

namespace ogbg::net {

// FMath::CeilLogTwo: the widest a SerializeInt field can ever be for this ValueMax. The engine's
// loop still stops early per value (see BitWriter::writeIntWrapped), so this is only a budget.
int ueIntBitCount(std::int32_t maxValue) {
    if (maxValue <= 1) {
        return 0;
    }
    int bits = 0;
    for (std::uint32_t value = static_cast<std::uint32_t>(maxValue) - 1u; value != 0; value >>= 1) {
        ++bits;
    }
    return bits;
}

BitWriter::BitWriter(std::size_t capacityBits)
    : buffer_((capacityBits + 7) / 8, 0), capacityBits_(capacityBits) {}

void BitWriter::writeBit(unsigned value) {
    if (numBits_ >= capacityBits_) {
        error_ = true;
        return;
    }
    if (value != 0) {
        buffer_[numBits_ / 8] =
            static_cast<unsigned char>(buffer_[numBits_ / 8] | (1u << (numBits_ % 8)));
    }
    ++numBits_;
}

void BitWriter::serialize(const void* data, std::size_t byteCount) {
    serializeBits(data, byteCount * 8);
}

void BitWriter::serializeBits(const void* data, std::size_t bitCount) {
    const unsigned char* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t bit = 0; bit < bitCount; ++bit) {
        writeBit((bytes[bit / 8] >> (bit % 8)) & 1u);
    }
}

void BitWriter::writeFloat(float value) {
    serialize(&value, sizeof(value));
}

void BitWriter::writeUInt8(unsigned value) {
    const unsigned char byte = static_cast<unsigned char>(value & 0xffu);
    serialize(&byte, 1);
}

void BitWriter::writeInt32(std::int32_t value) {
    serialize(&value, sizeof(value));
}

void BitWriter::writeUInt32(std::uint32_t value) {
    serialize(&value, sizeof(value));
}

void BitWriter::writeIntWrapped(std::int32_t value, std::int32_t maxValue) {
    // FBitWriter::WriteIntWrapped, research/bitwriter_418.cpp:135-158. Each iteration always
    // consumes one bit position; the loop stops as soon as the accumulated prefix plus the next
    // mask would reach ValueMax, so a small value costs the full width and a large one costs less.
    const std::uint32_t unsignedValue = static_cast<std::uint32_t>(value);
    const std::uint32_t unsignedMax = static_cast<std::uint32_t>(maxValue);
    std::uint32_t accumulated = 0;
    for (std::uint32_t mask = 1; accumulated + mask < unsignedMax && mask; mask *= 2) {
        if ((unsignedValue & mask) != 0) {
            writeBit(1);
            accumulated += mask;
        } else {
            writeBit(0);
        }
    }
}

void BitWriter::writeIntPacked(std::uint32_t value) {
    // FArchive::SerializeIntPacked, research/archive_418.cpp:936: seven value bits shifted up by
    // one, bit 0 of every byte is the "there is more" flag.
    std::uint32_t remaining = value;
    for (;;) {
        unsigned char next = static_cast<unsigned char>(remaining & 0x7fu) << 1;
        remaining >>= 7;
        if (remaining > 0) {
            next |= 1;
            writeUInt8(next);
        } else {
            writeUInt8(next);
            break;
        }
    }
}

void BitWriter::writeString(const std::string& value) {
    // FString's archive operator saves FString::Data.Num() (string_418.cpp:1369-1392), and that
    // array carries the null terminator, so a non-empty string costs its length plus one byte.
    // An empty string has Data.Num() == 0 and writes nothing behind the count.
    if (value.empty()) {
        writeInt32(0);
        return;
    }
    writeInt32(static_cast<std::int32_t>(value.size() + 1));
    for (char ch : value) {
        writeUInt8(static_cast<unsigned char>(ch));
    }
    writeUInt8(0);
}

BitReader::BitReader(const unsigned char* data, std::size_t numBits)
    : data_(data), numBits_(numBits) {}

unsigned BitReader::readBit() {
    if (posBits_ >= numBits_) {
        error_ = true;
        return 0;
    }
    const unsigned value = (data_[posBits_ / 8] >> (posBits_ % 8)) & 1u;
    ++posBits_;
    return value;
}

void BitReader::serialize(void* data, std::size_t byteCount) {
    serializeBits(data, byteCount * 8);
}

void BitReader::serializeBits(void* data, std::size_t bitCount) {
    unsigned char* bytes = static_cast<unsigned char*>(data);
    std::memset(bytes, 0, (bitCount + 7) / 8);
    for (std::size_t bit = 0; bit < bitCount; ++bit) {
        if (readBit() != 0) {
            bytes[bit / 8] = static_cast<unsigned char>(bytes[bit / 8] | (1u << (bit % 8)));
        }
    }
}

float BitReader::readFloat() {
    float value = 0.f;
    serialize(&value, sizeof(value));
    return value;
}

unsigned BitReader::readUInt8() {
    unsigned char byte = 0;
    serialize(&byte, 1);
    return byte;
}

std::int32_t BitReader::readInt32() {
    std::int32_t value = 0;
    serialize(&value, sizeof(value));
    return value;
}

std::uint32_t BitReader::readUInt32() {
    std::uint32_t value = 0;
    serialize(&value, sizeof(value));
    return value;
}

std::int32_t BitReader::readIntWrapped(std::int32_t maxValue) {
    // FBitReader::SerializeInt, research/bitreader_418.h:59-86: same early-stop condition as the
    // writer, evaluated against the bits accumulated so far, which is what makes the field
    // self-delimiting.
    const std::uint32_t unsignedMax = static_cast<std::uint32_t>(maxValue);
    std::uint32_t value = 0;
    for (std::uint32_t mask = 1; value + mask < unsignedMax && mask; mask *= 2) {
        if (readBit() != 0) {
            value |= mask;
        }
    }
    return static_cast<std::int32_t>(value);
}

std::uint32_t BitReader::readIntPacked() {
    std::uint32_t value = 0;
    unsigned count = 0;
    unsigned more = 1;
    while (more != 0) {
        const unsigned next = readUInt8();
        more = next & 1u;
        value |= static_cast<std::uint32_t>(next >> 1) << (7 * count);
        ++count;
        if (count > 5) {  // guard: a packed uint32 never needs more than five bytes
            error_ = true;
            break;
        }
    }
    return value;
}

std::string BitReader::readString() {
    // A negative count means UCS-2 (string_418.cpp:1290-1295). Either way the count covers the
    // null terminator, which the loader forces to '\0' (:1352-1355), so it is never part of the
    // value; a count of 1 is the empty string (:1360-1363).
    std::int32_t count = readInt32();
    if (count == 0) {
        return {};
    }
    if (count == INT32_MIN) {
        error_ = true;
        return {};
    }
    const bool wide = count < 0;
    if (wide) {
        count = -count;
    }
    if (count < 0) {
        // MIN_INT survived the negation, so the stream is corrupt (:1305-1311).
        error_ = true;
        return {};
    }
    // Validate the declared length before reserve() or iteration. FString data is
    // untrusted network input and may not extend past this bounded bit reader.
    const std::size_t bitsPerCharacter = wide ? 16 : 8;
    if (isError() || static_cast<std::size_t>(count) > bitsLeft() / bitsPerCharacter) {
        error_ = true;
        return {};
    }
    std::string result;
    result.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i) {
        if (wide) {
            // Keep the ASCII range so the value stays readable in logs.
            const unsigned unit = readUInt8() | (readUInt8() << 8);
            result += unit < 0x80u ? static_cast<char>(unit) : '?';
        } else {
            result += static_cast<char>(readUInt8());
        }
    }
    result.pop_back();
    return result;
}

std::vector<unsigned char> BitReader::readBytearray() {
    const std::int32_t num = readInt32();
    if (num <= 0) {
        return {};
    }
    std::vector<unsigned char> bytes(static_cast<std::size_t>(num), 0);
    for (std::int32_t i = 0; i < num; ++i) {
        bytes[static_cast<std::size_t>(i)] = static_cast<unsigned char>(readUInt8());
    }
    return bytes;
}

}  // namespace ogbg::net
