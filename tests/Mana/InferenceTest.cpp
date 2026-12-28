#include <gtest/gtest.h>

#include <Z/Mana/Types/Inference.hpp>
#include <Z/Zirsakht/Source/SourceManager.hpp>

namespace Z::Mana::Tests {
    using namespace Types;

    class InferenceTest : public testing::Test {
       protected:
        Zirsakht::Source::SourceManager sources;
        Zirsakht::Source::SourceId source = sources.add_memory("test.z", "");

        TypeTable types;
        Inference inference{types};

        TypeId fresh(VariableKind kind) {
            return inference.fresh(kind, "", {source, {0, 0}});
        }
        TypeId pointer(TypeId to) {
            return types.intern(PointerType{to, Mutability::Mut});
        }

        const TypeId i32     = types.intern(IntType{IntKind::I32});
        const TypeId u32     = types.intern(IntType{IntKind::U32});
        const TypeId f64     = types.intern(FloatType{FloatKind::F64});
        const TypeId boolean = types.intern(BoolType{});
        const TypeId error   = types.intern(ErrorType{});
    };

    TEST_F(InferenceTest, SolvesVariablesInsideTypes) {
        const auto a = fresh(VariableKind::Any);
        EXPECT_TRUE(inference.unify(pointer(a), pointer(i32)));
        EXPECT_EQ(inference.resolve(a), i32);
        EXPECT_EQ(inference.resolve_all(pointer(a)), pointer(i32));
        EXPECT_FALSE(inference.unify(a, boolean));
    }

    TEST_F(InferenceTest, LiteralVariablesAcceptOnlyTheirKind) {
        EXPECT_FALSE(inference.unify(fresh(VariableKind::Integer), f64));
        EXPECT_FALSE(inference.unify(fresh(VariableKind::SignedInteger), u32));
        EXPECT_FALSE(inference.unify(fresh(VariableKind::Float), i32));
        EXPECT_FALSE(inference.unify(fresh(VariableKind::Float),
                                     fresh(VariableKind::Integer)));
        EXPECT_TRUE(inference.unify(fresh(VariableKind::SignedInteger), i32));
    }

    TEST_F(InferenceTest, JoinedVariablesKeepBothConditions) {
        // In both orders: which one is older must not matter.
        for (const bool signed_first: {true, false}) {
            const auto a = fresh(signed_first ? VariableKind::SignedInteger
                                              : VariableKind::Integer);
            const auto b = fresh(signed_first ? VariableKind::Integer
                                              : VariableKind::SignedInteger);
            EXPECT_TRUE(inference.unify(a, b));
            EXPECT_FALSE(inference.unify(a, u32));
            EXPECT_TRUE(inference.finish().empty());
            EXPECT_EQ(inference.resolve(a), i32);
            EXPECT_EQ(inference.resolve(b), i32);
        }
    }

    TEST_F(InferenceTest, ATypeCannotContainItself) {
        const auto a = fresh(VariableKind::Any);
        EXPECT_FALSE(inference.unify(a, pointer(a)));

        const auto b = fresh(VariableKind::Any);
        EXPECT_TRUE(inference.unify(a, pointer(b)));
        EXPECT_FALSE(inference.unify(b, pointer(a)));
    }

    TEST_F(InferenceTest, AnErrorLeavesNothingToReport) {
        const auto a = fresh(VariableKind::Any);
        EXPECT_TRUE(inference.unify(pointer(a), error));
        EXPECT_TRUE(inference.finish().empty());
        EXPECT_EQ(inference.resolve(a), error);
    }

    TEST_F(InferenceTest, FinishReturnsWhatIsUndecided) {
        const auto a = fresh(VariableKind::Any);
        const auto b = fresh(VariableKind::Any);
        const auto c = fresh(VariableKind::Float);
        EXPECT_TRUE(inference.unify(a, b));
        EXPECT_EQ(inference.finish().size(), 1);
        EXPECT_EQ(inference.resolve(b), error);
        EXPECT_EQ(inference.resolve(c), f64);
    }
}  // namespace Z::Mana::Tests
