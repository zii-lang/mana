#include <gtest/gtest.h>

#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }

        /// The errors of statements in a function that returns `i32`.
        Errors in_function(std::string text) {
            return errors("let f = func(c: bool) : i32 {\n" + text + "\n};");
        }
    }  // namespace

    // `if`

    TEST(If, AnElseGivesItAValue) {
        EXPECT_EQ(Program("let x = if true => 1; else => 2; endif;").type("x"),
                  "u32");
        EXPECT_EQ(Program("let x = if true => 1; endif;").type("x"), "unit");
        EXPECT_EQ(
            Program("let x : i64 = if true => 1; else => 2; endif;").errors(),
            Errors{});
        EXPECT_EQ(errors("let x : i64 = if true => 1; endif;").size(), 1);
        EXPECT_EQ(Program("let x = if 1 when == 1 => 'a'; when == 2 => 'b';"
                          "else => 'c'; endif;")
                      .type("x"),
                  "char");
    }

    TEST(If, BranchesAgreeOnlyWhenThereIsAValue) {
        // V7, also when nothing uses the value.
        EXPECT_EQ(errors("if true => 1; else =>\ntrue; endif;"),
                  Errors{"V7 2:true"});
        EXPECT_EQ(errors("if 1 when == 1 => 1; when == 2 => true; endif;"),
                  Errors{});
        // K16
        EXPECT_EQ(errors("if 1 when all == 1 => 1; else => true; endif;"),
                  Errors{});
        EXPECT_EQ(Program("let x = if 1 when all == 1 => 1; else => 2; endif;")
                      .type("x"),
                  "unit");
    }

    TEST(If, ABranchThatNeverEndsIsIgnored) {
        EXPECT_EQ(in_function("let x : i32 = if c => return 1; else => 2; "
                              "endif; x;"),
                  Errors{});
        EXPECT_EQ(in_function("if c => return 1; else => return 2; endif;"),
                  Errors{});
        // Without an `else`, control goes on.
        EXPECT_EQ(in_function("if c => return 1; endif;").size(), 1);
        EXPECT_EQ(in_function("if c => return 1; endif; 2;"), Errors{});
        EXPECT_EQ(in_function("if c => return 1; else => return 2; endif;\n3;"),
                  Errors{"K21 3:3;"});
    }

    TEST(If, BranchesConvertToConst) {
        EXPECT_EQ(errors("let a : i32; let const b : i32 = 1;"
                         "let p : const *i32 = if true => &>a; else => &>b;"
                         "endif;"),
                  Errors{});
    }

    TEST(If, ConditionsAreBool) {
        EXPECT_EQ(errors("if 1 => 1; endif;"), Errors{"C-Expr 1:1"});
        EXPECT_EQ(errors("if 1 when 2 => 1; endif;"), Errors{"C-Expr 1:2"});
        EXPECT_EQ(errors("let p : *i32 = null;\nif p => 1; endif;"),
                  Errors{"C-Expr 2:p"});
    }

    TEST(If, HalfConditionsUseTheHeadersInOrder) {
        EXPECT_EQ(errors("if 1, true when == 2 and == false => 1; endif;"),
                  Errors{});
        EXPECT_EQ(errors("if 1, true when\n== 2 and == 3 => 1; endif;"),
                  Errors{"T-Eq 2:3"});
        EXPECT_EQ(errors("if 1 when == 1 and\n== 2 => 1; endif;"),
                  Errors{"C-Half 2:== 2"});
        // Each clause starts again.
        EXPECT_EQ(errors("if 1 when == 1 => 1; when > 2 => 2; endif;"),
                  Errors{});
        EXPECT_EQ(errors("if true when\n< false => 1; endif;"),
                  Errors{"T-Ord 2:< false"});
    }

    TEST(If, OrStartsAtTheSameHeader) {
        EXPECT_EQ(errors("if 1 when == 1 or == 2 => 1; endif;"), Errors{});
        EXPECT_EQ(errors("if 1, 2 when\n== 1 and == 2 or == 3 => 1; endif;"),
                  Errors{"K4 2:== 1 and == 2 or == 3"});
        EXPECT_EQ(errors("if 1, true when (== 1 or == 2) and == true => 1; "
                         "endif;"),
                  Errors{});
    }

    TEST(If, FunctionConditions) {
        const std::string f =
            "let add = func(a: i32, b: i32) : i32 { a + b; };"
            "let one = func(a: i32) : bool { a == 1; };\n";
        EXPECT_EQ(errors(f + "if 1, 2 when [] add == 3 => 1;"
                             "when [] one => 2; when [4] one => 3;"
                             "when [1, 2] add > 0 => 4; endif;"),
                  Errors{});
        EXPECT_EQ(errors(f + "if 1 when [] add == 3 => 1; endif;"),
                  Errors{"C-PassAll 2:[] add == 3"});
        EXPECT_EQ(errors(f + "if true when [] one => 1; endif;"),
                  Errors{"C-PassAll 2:true"});
        EXPECT_EQ(errors(f + "if 1, 2 when [] add => 1; endif;"),
                  Errors{"C-PassAll 2:[] add"});
        EXPECT_EQ(errors(f + "if 1 when [1] add == 2 => 1; endif;").size(), 1);
    }

    // `loop`

    TEST(Loop, IsUnit) {
        EXPECT_EQ(errors("let i = 0; loop i < 3 => { i += 1; true; } endloop;"),
                  Errors{});
        EXPECT_EQ(
            Program("let x = loop false => 1; else => 'a'; endloop;").type("x"),
            "unit");
    }

    TEST(Loop, AnEndlessLoopIsNever) {
        EXPECT_EQ(in_function("loop true => { if c => return 1; endif; } "
                              "endloop;"),
                  Errors{});
        EXPECT_EQ(in_function("loop when true => return 1; endloop;"),
                  Errors{});
        // The check is one of form (V11).
        EXPECT_EQ(in_function("loop 1 == 1 => return 1; endloop;").size(), 1);
        EXPECT_EQ(in_function("loop true => break; endloop;").size(), 1);
        EXPECT_EQ(
            in_function("loop true => return 1; else => 1; endloop;").size(),
            1);
        // The `break` is of the inner loop.
        EXPECT_EQ(in_function("loop true => { loop c => break; endloop; } "
                              "endloop;"),
                  Errors{});
        EXPECT_EQ(in_function("label o:\nloop true => { loop c => break o; "
                              "endloop; } endloop;")
                      .size(),
                  1);
    }

    TEST(Loop, BreakAndContinue) {
        EXPECT_EQ(errors("loop true => { break; } endloop;"
                         "loop true => { continue; } endloop;"),
                  Errors{});
        EXPECT_EQ(errors("break;"), Errors{"T-Break 1:break;"});
        EXPECT_EQ(errors("{ continue; }"), Errors{"T-Continue 1:continue;"});
        // Not into the enclosing function (L = ∅).
        EXPECT_EQ(errors("loop false => { let f = func() {\nbreak; }; } "
                         "endloop;"),
                  Errors{"T-Break 2:break;"});
        // The `else` is outside the loop.
        EXPECT_EQ(errors("loop false => 1; else =>\nbreak; endloop;"),
                  Errors{"T-Break 2:break;"});
    }

    TEST(Loop, LabelsNameTheLoopAfterThem) {
        EXPECT_EQ(errors("label a: loop false => { loop false => { break a; }"
                         "endloop; continue a; } endloop;"),
                  Errors{});
        EXPECT_EQ(errors("label a: 1; loop false => {\nbreak a; } endloop;"),
                  Errors{"T-Break 2:break a;"});
        EXPECT_EQ(errors("label a: { loop false => {\nbreak a; } endloop; }"),
                  Errors{"T-Break 2:break a;"});
    }

    // `goto`

    TEST(Goto, FindsALabelInTheBlocksAroundIt) {
        EXPECT_EQ(errors("label a: { goto a; }"), Errors{});
        EXPECT_EQ(errors("if true => goto a; endif; 1; label a:"), Errors{});
        EXPECT_EQ(errors("if true => goto\na; endif; { label a: }"),
                  Errors{"K10 2:a"});
        EXPECT_EQ(errors("label a: let f = func() { goto\na; };"),
                  Errors{"K10 2:a"});
        EXPECT_EQ(errors("label a:\nlabel a:"), Errors{"T-Label 2:a"});
        // The inner one is meant.
        EXPECT_EQ(errors("label a: { label a: }"), Errors{});
    }

    TEST(Goto, CannotSkipALet) {
        EXPECT_EQ(errors("if true => {\ngoto a; } endif; let x = 1; label a:"),
                  Errors{"K10 2:goto a;"});
        // Also the `let` that contains the `goto`.
        EXPECT_EQ(
            errors("let x = if true =>\ngoto a; else => 1; endif; label a:"),
            Errors{"K10 2:goto a;"});
        // Backwards is fine: the `let` runs again (EC4).
        EXPECT_EQ(errors("label a: let x = 1; if x == 1 => goto a; endif;"),
                  Errors{});
        // A `let` of an inner block, or a function, is not skipped.
        EXPECT_EQ(errors("if true => goto a; endif; { let x = 1; }"
                         "let f = func() { }; label a:"),
                  Errors{});
    }

    TEST(Goto, ALabelThatIsReachedEndsDeadCode) {
        // The example of T-BlockDiverge.
        EXPECT_EQ(errors("let f = func() : str {\n"
                         "goto l; return \"ok\"; label l:\n1; };"),
                  (Errors{"K21 2:return \"ok\";", "T-Func 3:1"}));
        EXPECT_EQ(in_function("if c => goto l; endif; return 1; label l: 2;"),
                  Errors{});
        // Nothing leads to the label, so the end is not reached.
        EXPECT_EQ(in_function("return 1; label l:\ntrue;"),
                  Errors{"K21 3:true;"});
        // The `goto` itself is never reached.
        EXPECT_EQ(in_function("return 1;\ngoto l; label l: true;"),
                  Errors{"K21 3:goto l;"});
    }
}  // namespace Z::Mana::Tests
