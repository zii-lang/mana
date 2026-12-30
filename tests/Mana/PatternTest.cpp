#include <gtest/gtest.h>

#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        const std::string types =
            "type e = enum { A, B };"
            "type v = vari { U, P(i32, bool), F { a: i32, b: e } };"
            "type t = vari { L, N(*t, u8) };\n";

        Errors errors(std::string text) {
            return Program(types + std::move(text)).errors();
        }

        /// The type that `x` gets when the pattern binds it.
        std::string bound(std::string subject, std::string pattern) {
            const Program program(types + "let f = func(s: " + subject +
                                  ") { if s is " + pattern +
                                  " => x; endif; };");
            std::string   out;
            for (const auto& error: program.errors()) out += error + ";";
            return out.empty() ? program.type("x") : out;
        }

        /// The type of an `if` with these clauses and no `else`.
        std::string value(std::string headers, std::string clauses) {
            const Program program(types +
                                  "let f = func(s: v, e1: e, b: bool, "
                                  "n: i32, p: *v) { let x = if " +
                                  headers + clauses + " endif; };");
            std::string   out;
            for (const auto& error: program.errors()) out += error + ";";
            return out.empty() ? program.type("x") : out;
        }
    }  // namespace

    TEST(Pattern, Bindings) {
        EXPECT_EQ(bound("v", "x"), "v");
        EXPECT_EQ(bound("v", "v::P(x, _)"), "i32");
        EXPECT_EQ(bound("v", "v::F { a: x, b: _ }"), "i32");
        EXPECT_EQ(bound("v", "v::F { b: x, a: 1 }"), "e");
        EXPECT_EQ(errors("let f = func(s: v) : i32 {"
                         "if s is v::F { a, b: e::A } => a; else => 0; "
                         "endif; };"),
                  Errors{});
        // A binding is a variable.
        EXPECT_EQ(errors("if 1 is x => x += 1; endif;"), Errors{});
    }

    TEST(Pattern, ThroughAPointerBindsPointers) {
        EXPECT_EQ(bound("*v", "v::P(x, _)"), "*i32");
        EXPECT_EQ(bound("const *v", "v::P(x, _)"), "const *i32");
        // A binding alone is the pointer itself.
        EXPECT_EQ(bound("*v", "x"), "*v");
        // One more for each pointer.
        EXPECT_EQ(bound("* *v", "v::P(x, _)"), "* *i32");
        EXPECT_EQ(bound("const *t", "t::N(t::N(_, x), _)"), "const * *u8");
        EXPECT_EQ(bound("t", "t::N(x, _)"), "*t");
        // Outside the inner pattern there is no pointer again.
        EXPECT_EQ(bound("t", "t::N(t::L, x)"), "u8");
        EXPECT_EQ(bound("*i32", "1"), "P-Lit 2:1;T-Var 2:x;");
    }

    TEST(Pattern, Literals) {
        EXPECT_EQ(errors("if -1 is -1 => 1; endif; if 1.5 is -1.5 => 1; endif;"
                         "if 'a' is 'a' => 1; endif;"
                         "if \"a\" is \"b\" => 1; endif;"
                         "if true is false => 1; endif;"),
                  Errors{});
        EXPECT_EQ(errors("let p : const *i32 = null;"
                         "if p is null => 1; endif;"),
                  Errors{});
        EXPECT_EQ(errors("if 1 is null => 1; endif;"), Errors{"P-Lit 2:null"});
        EXPECT_EQ(errors("if 1 is 'a' => 1; endif;"), Errors{"P-Lit 2:'a'"});
        EXPECT_EQ(errors("let a : u8;\nif a is 256 => 1; endif;"),
                  Errors{"L2 3:256"});
        EXPECT_EQ(errors("let a : u8;\nif a is -1 => 1; endif;"),
                  Errors{"L7 3:-1"});
    }

    TEST(Pattern, Cases) {
        const std::string s = "let s = v::U;\n";
        EXPECT_EQ(errors(s + "if s is v::X => 1; endif;"),
                  Errors{"P-Ctor 3:X"});
        EXPECT_EQ(errors(s + "if s is e::A => 1; endif;"),
                  Errors{"P-Ctor 3:e::A"});
        EXPECT_EQ(errors(s + "if s is v::P(x) => x; endif;"),
                  Errors{"P-Ctor 3:v::P(x)"});
        EXPECT_EQ(errors(s + "if s is v::P => 1; endif;"),
                  Errors{"P-Ctor 3:v::P"});
        EXPECT_EQ(errors(s + "if s is v::U(x) => x; endif;"),
                  Errors{"K20 3:v::U(x)"});
        EXPECT_EQ(errors(s + "if s is v::F(x) => x; endif;"),
                  Errors{"K20 3:v::F(x)"});
        EXPECT_EQ(errors(s + "if s is v::P { a } => a; endif;"),
                  Errors{"K20 3:v::P { a }"});
        EXPECT_EQ(errors(s + "if s is v::F { a } => a; endif;"),
                  Errors{"P-CtorFields 3:v::F { a }"});
        EXPECT_EQ(errors(s + "if s is v::F { a, b, c } => c; endif;"),
                  Errors{"P-CtorFields 3:c"});
        EXPECT_EQ(errors(s + "if s is v::F { a: 1, b, a: 2 } => b; endif;"),
                  Errors{"P-CtorFields 3:a"});
        EXPECT_EQ(errors("if e::A is e::A(x) => x; endif;"),
                  Errors{"P-Enum 2:e::A(x)"});
        EXPECT_EQ(errors("if 1 is i32::A => 1; endif;"), Errors{"P-Ctor 2:A"});
        // What a wrong pattern binds is not reported again.
        EXPECT_EQ(errors("if 1 is v::P(x, y) => x + y; endif;"),
                  Errors{"P-Ctor 2:v::P(x, y)"});
    }

    TEST(Pattern, BothSidesOfAnOrBindOneType) {
        EXPECT_EQ(errors("type o = vari { A(i32), B(i32), C(bool) };"
                         "let s = o::A(1);"
                         "if s when is o::A(x) or is o::B(x) => x + 1; endif;"),
                  Errors{});
        EXPECT_EQ(errors("type o = vari { A(i32), B(i32), C(bool) };"
                         "let s = o::A(1);\n"
                         "if s when is o::A(x) or is o::C(x) => x; endif;"),
                  Errors{"K4 3:x"});
    }

    TEST(Pattern, UsesAHeader) {
        EXPECT_EQ(errors("if 1, true when is x and is true => x + 1; endif;"),
                  Errors{});
        EXPECT_EQ(errors("if 1 when is 1 and is 2 => 1; endif;"),
                  Errors{"C-IsHalf 2:is 2"});
        // An explicit subject does not.
        EXPECT_EQ(errors("if 1 when 'a' is x and is 1 => x == 'b'; endif;"),
                  Errors{});
    }

    // Exhaustiveness

    TEST(Exhaustiveness, Cases) {
        EXPECT_EQ(value("s",
                        " when is v::U => 1; when is v::P(_, _) => 2;"
                        "when is v::F { a: _, b: _ } => 3;"),
                  "u32");
        EXPECT_EQ(value("s", " when is v::U => 1; when is v::P(_, _) => 2;"),
                  "unit");
        EXPECT_EQ(value("s", " when is v::U => 1; when is x => 2;"), "u32");
        EXPECT_EQ(value("e1", " when is e::A => 1; when is e::B => 2;"), "u32");
        EXPECT_EQ(value("b", " when is true => 1; when is false => 2;"), "u32");
        EXPECT_EQ(value("n", " when is 1 => 1; when is 2 => 2;"), "unit");
        EXPECT_EQ(value("n", " when is 1 => 1; when is _ => 2;"), "u32");
        // Through a pointer.
        EXPECT_EQ(value("p",
                        " when is v::U => 1; when is v::P(_, _) => 2;"
                        "when is v::F { a: _, b: _ } => 3;"),
                  "u32");
    }

    TEST(Exhaustiveness, NestedPatterns) {
        const std::string rest =
            " when is v::U => 1; when is v::F { a: _, b: e::A } => 2;";
        EXPECT_EQ(value("s", rest + "when is v::P(_, true) => 3;"
                                    "when is v::P(_, false) => 4;"
                                    "when is v::F { b: e::B, a: _ } => 5;"),
                  "u32");
        EXPECT_EQ(value("s", rest + "when is v::P(_, true) => 3;"
                                    "when is v::P(1, false) => 4;"
                                    "when is v::F { b: e::B, a: _ } => 5;"),
                  "unit");
    }

    TEST(Exhaustiveness, SeveralHeaders) {
        EXPECT_EQ(value("b, e1",
                        " when is true and is e::A => 1;"
                        "when is false => 2; when is _ and is e::B "
                        "=> 3;"),
                  "u32");
        EXPECT_EQ(value("b, e1",
                        " when is true and is e::A => 1;"
                        "when is false and is e::B => 2;"),
                  "unit");
    }

    TEST(Exhaustiveness, OtherConditions) {
        // A half-condition covers nothing.
        EXPECT_EQ(value("n", " when == 1 => 1; when is _ => 2;"), "u32");
        EXPECT_EQ(value("n", " when == 1 => 1;"), "unit");
        EXPECT_EQ(value("b, n",
                        " when is true => 1; when is false and == 1 "
                        "=> 2;"),
                  "unit");
        // Any other form rules it out.
        EXPECT_EQ(value("n", " when b => 1; when is _ => 2;"), "unit");
        EXPECT_EQ(value("b", " when is true or is false => 1;"), "unit");
        EXPECT_EQ(value("b", " when all is true => 1; when is false => 2;"),
                  "unit");
        EXPECT_EQ(value("n", " when b is true and is _ => 1;"), "unit");
        EXPECT_EQ(value("n", " when b is y and is _ => 1;"), "u32");
    }

    TEST(Exhaustiveness, ShortForm) {
        // The same check as for clauses (T-IfShortIs).
        EXPECT_EQ(value("n is y", " => y;"), "i32");
        EXPECT_EQ(value("n is _", " => 'a';"), "char");
        EXPECT_EQ(value("n is 1", " => 'a';"), "unit");
        EXPECT_EQ(value("s is v::U", " => 1;"), "unit");
        EXPECT_EQ(value("b is true", " => 1;"), "unit");
        EXPECT_EQ(value("b", " => 1;"), "unit");
        const std::string only = "type o = vari { A(i32) }; let s = o::A(1);\n";
        EXPECT_EQ(errors(only + "let a : i32 = if s is o::A(x) => x; endif;"
                                "let p = &>s;"
                                "let b : *i32 = if p is o::A(x) => x; endif;"),
                  Errors{});
        // The pattern in it can still fail.
        EXPECT_EQ(errors(only + "let a : i32 = if s is o::A(1) => 2; endif;"),
                  Errors{"T-Let 3:if s is o::A(1) => 2; endif"});
        // A loop has no value (V8).
        EXPECT_EQ(errors(only + "let a : i32 = loop s is o::A(x) => x; "
                                "endloop;")
                      .size(),
                  1);
    }

    TEST(Exhaustiveness, TheBodiesAgree) {
        EXPECT_EQ(errors("if true when is true => 1; when is false =>\n'a';"
                         "endif;"),
                  Errors{"V7 3:'a'"});
        EXPECT_EQ(errors("let f = func(b: bool) : i32 { if b "
                         "when is true => return 1; when is false => return 2; "
                         "endif; };"),
                  Errors{});
        // A mistake in a pattern hides whether the `if` has a value.
        EXPECT_EQ(errors("let a : i32 = if true when is true => 1;"
                         "when is 'a' => 2; endif;"),
                  Errors{"P-Lit 2:'a'"});
    }
}  // namespace Z::Mana::Tests
