#include <gtest/gtest.h>

#include <Z/Mana/Types/TypeTable.hpp>
#include <cstdint>
#include <limits>
#include <vector>

namespace Z::Mana::Types {
    TEST(TypeTable, EveryDistinctTypeHasItsOwnId) {
        TypeTable  types;
        const auto i32 = types.intern(IntType{IntKind::I32});
        const auto u32 = types.intern(IntType{IntKind::U32});

        // Types that differ in one part only, or have the same parts in
        // another order.
        const std::vector<Type> distinct = {
            IntType{IntKind::I32},
            IntType{IntKind::U32},
            IntType{IntKind::I8},
            FloatType{FloatKind::F32},
            FloatType{FloatKind::F64},
            BoolType{},
            CharType{},
            UnitType{},
            NeverType{},
            ErrorType{},
            PointerType{i32, Mutability::Mut},
            PointerType{i32, Mutability::Const},
            PointerType{u32, Mutability::Mut},
            ArrayType{i32, 0},
            ArrayType{i32, 4},
            ArrayType{i32, std::numeric_limits<std::uint64_t>::max()},
            ArrayType{u32, 4},
            FunctionType{i32, u32},
            FunctionType{u32, i32},
            NamedType{DeclId{0}, {}},
            NamedType{DeclId{1}, {}},
            NamedType{DeclId{0}, {i32}},
            NamedType{DeclId{0}, {i32, u32}},
            NamedType{DeclId{0}, {u32, i32}},
        };

        std::vector<TypeId> ids;
        for (const auto& type: distinct) {
            ids.push_back(types.intern(type));
        }

        for (std::size_t i = 0; i < distinct.size(); ++i) {
            EXPECT_EQ(types.intern(distinct[i]), ids[i]) << i;
            EXPECT_EQ(types.get(ids[i]), distinct[i]) << i;
            for (std::size_t j = 0; j < i; ++j) {
                EXPECT_NE(ids[i], ids[j]) << i << " and " << j;
            }
        }
    }

    TEST(TypeTable, NestedTypesAreShared) {
        TypeTable  types;
        const auto make = [&types] {
            // *i32 -> *i32[3]
            const auto i32 = types.intern(IntType{IntKind::I32});
            const auto pointer =
                types.intern(PointerType{i32, Mutability::Mut});
            const auto array = types.intern(ArrayType{pointer, 3});
            return types.intern(FunctionType{pointer, array});
        };

        EXPECT_EQ(make(), make());
    }

    TEST(TypeTable, TypesStayValidWhenTheTableGrows) {
        TypeTable   types;
        const auto  i32  = types.intern(IntType{IntKind::I32});
        const auto& type = types.get(i32);

        for (std::uint64_t size = 0; size < 10'000; ++size) {
            types.intern(ArrayType{i32, size});
        }

        EXPECT_EQ(&types.get(i32), &type);
        EXPECT_EQ(type, Type(IntType{IntKind::I32}));
    }
}  // namespace Z::Mana::Types
