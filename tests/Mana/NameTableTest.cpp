#include <gtest/gtest.h>

#include <Z/Mana/Names/NameTable.hpp>
#include <string>

namespace Z::Mana::Names {
    TEST(NameTable, SameTextGivesTheSameId) {
        NameTable         names;
        const std::string copy = "total";

        const auto id = names.intern("total");

        EXPECT_EQ(names.intern(copy), id);
        EXPECT_NE(names.intern("Total"), id);
        EXPECT_NE(names.intern(""), id);
        EXPECT_EQ(names.text(id), "total");
        EXPECT_EQ(names.text(names.intern("")), "");
    }

    TEST(NameTable, TextStaysValidWhenTheTableGrows) {
        NameTable  names;
        const auto id   = names.intern("x");
        const auto text = names.text(id);

        for (int i = 0; i < 10'000; ++i) {
            names.intern("name" + std::to_string(i));
        }

        EXPECT_EQ(text, "x");
        EXPECT_EQ(names.text(id).data(), text.data());
        EXPECT_EQ(names.intern("x"), id);
    }
}  // namespace Z::Mana::Names
