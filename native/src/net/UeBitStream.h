#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace ogbg::net {

// FMath::CeilLogTwo: the widest a SerializeInt field can ever be for this ValueMax. Only a budget,
// because the engine's read/write loops below stop early for larger values.
int ueIntBitCount(std::int32_t maxValue);

// BestSignedDifference/MakeRelative, research/unrealnetwork_418.h:30-37. Both need a power-of-two
// Max, which holds for MAX_PACKETID and MAX_CHSEQUENCE.
inline std::int32_t ueMakeRelative(std::int32_t value, std::int32_t reference, std::int32_t max) {
    return reference + (((value - reference + max / 2) & (max - 1)) - max / 2);
}

// UE4 FBitWriter bit order: the least significant bit of each byte is written first, so a
// byte-aligned memcpy and a bitwise copy produce identical bytes. Everything the net protocol
// needs is here; capacity is fixed, and overflow/underflow set an error flag like the engine does.
class BitWriter {
public:
    explicit BitWriter(std::size_t capacityBits);

    void writeBit(unsigned value);
    void serialize(const void* data, std::size_t byteCount);
    void serializeBits(const void* data, std::size_t bitCount);
    void writeFloat(float value);
    void writeUInt8(unsigned value);
    void writeInt32(std::int32_t value);
    void writeUInt32(std::uint32_t value);
    void writeIntWrapped(std::int32_t value, std::int32_t maxValue);
    void writeIntPacked(std::uint32_t value);
    // FString::Serialize over the wire: int32 length, 0 for empty, positive means that many ANSI
    // characters, negative means -length UTF-16 characters. Strings here are always ASCII.
    void writeString(const std::string& value);

    // The bytes have to go as well: writeBit only ever sets bits, so a reused writer would OR the
    // new content over the previous datagram's leftovers.
    void reset() {
        numBits_ = 0;
        error_ = false;
        std::memset(buffer_.data(), 0, buffer_.size());
    }

    const unsigned char* data() const { return buffer_.data(); }
    std::size_t numBits() const { return numBits_; }
    std::size_t numBytes() const { return (numBits_ + 7) / 8; }
    bool isError() const { return error_; }

private:
    std::vector<unsigned char> buffer_;
    std::size_t capacityBits_ = 0;
    std::size_t numBits_ = 0;
    bool error_ = false;
};

class BitReader {
public:
    BitReader(const unsigned char* data, std::size_t numBits);

    unsigned readBit();
    void serialize(void* data, std::size_t byteCount);
    void serializeBits(void* data, std::size_t bitCount);
    float readFloat();
    unsigned readUInt8();
    std::int32_t readInt32();
    std::uint32_t readUInt32();
    std::int32_t readIntWrapped(std::int32_t maxValue);
    std::uint32_t readIntPacked();
    std::string readString();
    std::vector<unsigned char> readBytearray();  // TArray<uint8> operator<<

    void skipBits(std::size_t count) { posBits_ += count; }
    void setNumBits(std::size_t count) { numBits_ = count; }

    std::size_t bitsLeft() const { return numBits_ > posBits_ ? numBits_ - posBits_ : 0; }
    std::size_t posBits() const { return posBits_; }
    bool atEnd() const { return posBits_ >= numBits_; }
    bool isError() const { return error_; }

private:
    const unsigned char* data_ = nullptr;
    std::size_t numBits_ = 0;
    std::size_t posBits_ = 0;
    bool error_ = false;
};

}  // namespace ogbg::net
