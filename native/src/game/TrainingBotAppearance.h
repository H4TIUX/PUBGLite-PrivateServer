#pragma once

#include "game/TrainingAvatarWire.h"

#include <random>

namespace ogbg::game::training {

inline int botAppearanceSimilarity(const AvatarAppearance& a, const AvatarAppearance& b) {
    const bool sameBody=a.female==b.female;
    return 3*(a.outfit[0]==b.outfit[0])+2*(sameBody && a.face==b.face)+2*(sameBody && a.hair==b.hair)+
        (a.outfit[1]==b.outfit[1])+(a.outfit[2]==b.outfit[2])+sameBody+(a.hat==b.hat);
}

inline AvatarAppearance randomBotAppearance(std::mt19937& random) {
    // Faces and hairstyles come from the stock AvatarInit table and have
    // shared IDs for the two body models. The clothes below are from the
    // stock wardrobe audit and were accepted on both models.
    constexpr std::array faces{401999,401998,401997,401996,401995,401994,401993};
    constexpr std::array hairstyles{40605001,40605002,40605003,40605004,40605005,
                                    40605006,40605007,40605008,40605009};
    constexpr std::array hats{401003,401004,401005,401006,401008,401009,401014,401019,401020};
    constexpr std::array tops{403001,403003,403004,403005,403006,403008,403009,403013,403014,403016};
    constexpr std::array trousers{404001,404006,404007,404008};
    constexpr std::array shoes{405001,405004,405005,405006,405007};
    const auto pick = [&](const auto& options) {
        return options[std::uniform_int_distribution<std::size_t>{0,options.size()-1}(random)];
    };
    return {std::bernoulli_distribution{.5}(random), pick(faces), pick(hairstyles), pick(hats),
            {pick(tops),pick(trousers),pick(shoes)}};
}

}
