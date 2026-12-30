#include <gtest/gtest.h>

#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }
    }  // namespace

    TEST(Function, TypesAreCurried) {
        const Program program(
            "let f = func(a: i32, b: bool) : char { return 'a'; };"
            "let g = func() : i32 { return 1; };"
            "let x = f(1); let y = f(1, true); let z = f(1)(true); let w = "
            "g();");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("f"), "i32 -> bool -> char");
        EXPECT_EQ(program.type("g"), "unit -> i32");
        EXPECT_EQ(program.type("x"), "bool -> char");
        EXPECT_EQ(program.type("y"), "char");
        EXPECT_EQ(program.type("z"), "char");
        EXPECT_EQ(program.type("w"), "i32");
    }

    TEST(Function, UnderscoreParametersArePartOfTheType) {
        const Program program(
            "let f = func(_: i32, _: bool) : char { 'a'; }; let x = f(1);"
            "let g : i32 -> i32 -> i32 = func(_, _) { 1; };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("f"), "i32 -> bool -> char");
        EXPECT_EQ(program.type("x"), "bool -> char");
    }

    TEST(Function, TheLastStatementIsTheResult) {
        EXPECT_EQ(errors("let f = func(a: i32) : i32 { a; };"), Errors{});
        EXPECT_EQ(errors("let f = func(a: i32) : i32 { { a; } };"), Errors{});
        EXPECT_EQ(errors("let f = func(a: i32) : bool {\na; };"),
                  Errors{"T-Func 2:a"});
        EXPECT_EQ(errors("let f = func() : i32 {\nlet a = 1; };"),
                  Errors{"T-Func 2:let a = 1"});
        EXPECT_EQ(errors("let f = func() : i32 { };"), Errors{"T-Func 1:{ }"});
        EXPECT_EQ(Program("let f = func(a: i32) { a; };").type("f"),
                  "i32 -> i32");
        EXPECT_EQ(Program("let f = func(a: i32) { let _ = a; };").type("f"),
                  "i32 -> unit");
        EXPECT_EQ(Program("let f = func() { };").type("f"), "unit -> unit");
        // The pointer converts where the value is given back.
        EXPECT_EQ(errors("let f = func(p: *i32) : const *i32 { { p; } };"),
                  Errors{});
    }

    TEST(Function, Return) {
        EXPECT_EQ(errors("let f = func() : i32 { return 1; };"), Errors{});
        EXPECT_EQ(errors("let f = func() : i32 { return\ntrue; };"),
                  Errors{"T-Return 2:true"});
        EXPECT_EQ(errors("let f = func() : i32 {\nreturn; };"),
                  Errors{"T-ReturnUnit 2:return;"});
        EXPECT_EQ(errors("let f = func() { return; };"), Errors{});
        EXPECT_EQ(errors("return;"), Errors{"T-Return 1:return;"});
        EXPECT_EQ(errors("{ return missing; }"),
                  (Errors{"T-Return 1:return missing;", "T-Var 1:missing"}));
        // The return belongs to the inner function.
        EXPECT_EQ(
            errors("let f = func() : i32 {"
                   "let g = func() : bool { return true; }; return 1; };"),
            Errors{});
    }

    TEST(Function, CodeAfterAReturnIsNotReached) {
        // The block never ends, so its last statement does not matter (K21).
        const Program program(
            "let f = func() : i32 { return 1;\ntrue;\nfalse; };");
        EXPECT_EQ(program.errors(), Errors{"K21 2:true;"});
        EXPECT_EQ(errors("let f = func() : i32 { { return 1; } };"), Errors{});
    }

    TEST(Function, ParametersAndResultsAreInferred) {
        EXPECT_EQ(Program("let f = func(a) { return a + 1; };").type("f"),
                  "u32 -> u32");
        EXPECT_EQ(Program("let f = func(a, b: i64) { a < b; };").type("f"),
                  "i64 -> i64 -> bool");
        EXPECT_EQ(Program("let f = func(g) { g(1, true) + 1.5; };").type("f"),
                  "(u32 -> bool -> f64) -> f64");
        EXPECT_EQ(Program("let f = func(g) { g() && true; };").type("f"),
                  "(unit -> bool) -> bool");
        EXPECT_EQ(errors("let f = func(a) { a; };"), Errors{"T-Func 1:a"});
        EXPECT_EQ(errors("let f = func(a) { a(a); };"), Errors{"T-App 1:a(a)"});
    }

    TEST(Function, AFinishedFunctionIsNotChangedByItsUses) {
        // K3: there is one type, and the group of `f` decided it.
        EXPECT_EQ(errors("let f = func(a) { a + 1; };\n"
                         "let g = func(b: i64) { f(b); };"),
                  Errors{"T-App 2:b"});
    }

    TEST(Function, FunctionsOfAGroupAreInferredTogether) {
        const Program program(
            "let even = func(n) { odd(n); };"
            "let odd = func(n: u8) : bool { even(n); };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("even"), "u8 -> bool");

        EXPECT_EQ(errors("let f = func(n: u8) : u8 { return f(n - 1); };"),
                  Errors{});
        EXPECT_EQ(errors("let f = func(n: u8) : u8 {\nreturn f(true); };"),
                  Errors{"T-App 2:true"});
    }

    TEST(Function, OrderInTheSourceDoesNotMatter) {
        const Program program(
            "let a = func(n) { b(n); }; let b = func(n) { c(n); };"
            "let c = func(n: i8) { n; };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("a"), "i8 -> i8");
    }

    TEST(Function, ALongChainOfCalls) {
        std::string text;
        for (int i = 0; i < 5'000; ++i) {
            text += "let fn" + std::to_string(i) + " = func(n: u8) { fn" +
                    std::to_string(i + 1) + "(n); };\n";
        }
        text += "let fn5000 = func(n: u8) { n; };";
        EXPECT_EQ(errors(text), Errors{});
    }

    TEST(Function, WrongArguments) {
        const std::string f =
            "let f = func(a: i32) : i32 { a; };"
            "let g = func() { };\n";
        EXPECT_EQ(errors(f + "f(true);"), Errors{"T-App 2:true"});
        EXPECT_EQ(errors(f + "f(1, 2);"), Errors{"T-App 2:2"});
        EXPECT_EQ(errors(f + "f();"), Errors{"T-App0 2:f()"});
        EXPECT_EQ(errors(f + "g(1);"), Errors{"T-App 2:1"});
        EXPECT_EQ(errors(f + "1(2);"), Errors{"T-App 2:1"});
        EXPECT_EQ(errors(f + "true();"), Errors{"T-App 2:true"});
        EXPECT_EQ(errors(f + "missing(1, other);"),
                  (Errors{"T-Var 2:missing", "T-Var 2:other"}));
    }

    TEST(Function, ArgumentsConvertToConst) {
        const std::string f =
            "let f = func(p: const *i32) { };"
            "let g = func(p: *i32) { };\n"
            "let a : i32; let const c : i32 = 1;";
        EXPECT_EQ(errors(f + "f(&>a); f(&>c); f(null); g(&>a);"), Errors{});
        EXPECT_EQ(errors(f + "\ng(&>c);"), Errors{"T-App 3:&>c"});
    }

    TEST(Function, FunctionsAreValues) {
        const Program program(
            "let f = func(a: i32) : i32 { a; };"
            "let apply = func(g: i32 -> i32, a: i32) : i32 { g(a); };"
            "let x = apply(f, 1); let y = apply(func(a) { a * 2; }, 1);"
            "let z : i32 -> bool = func(a) { a == 1; };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("z"), "i32 -> bool");
        // The type of the parameter is known from outside, so its fields and
        // elements can be used.
        EXPECT_EQ(errors("let z : *i32 -> i32 = func(p) { *>p; };"), Errors{});
        EXPECT_EQ(errors("let z : i32 -> i32 = func(a: bool) { 1; };"),
                  Errors{"T-Let 1:func(a: bool) { 1; }"});
    }

    TEST(Function, ALocalFunctionIsInferredWithTheCodeAroundIt) {
        EXPECT_EQ(errors("{ let f = func(a) { a; }; let b : i64 = f(1); }"),
                  Errors{});
    }

    TEST(Function, ParametersAreVariables) {
        EXPECT_EQ(errors("let f = func(a: i32) { a = 2; a += 1; };"), Errors{});
    }

    TEST(Function, AFunctionVariableCanBeReplaced) {
        const std::string f =
            "let f = func(a: i32) { a; };"
            "let const c = func(a: i32) { a; };\n";
        EXPECT_EQ(errors(f + "f = c;"), Errors{});
        EXPECT_EQ(errors(f + "c = f;"), Errors{"M1 2:c"});
        EXPECT_EQ(errors(f + "f = 1;"), Errors{"T-Assign 2:1"});
    }

    TEST(Function, FunctionsUseConstants) {
        EXPECT_EQ(errors("let f = func(a: i32[n]) { a[n - 1]; };"
                         "let const n : usize = 4;"),
                  Errors{});
    }

    TEST(Function, FunctionsCannotBeCompared) {
        EXPECT_EQ(errors("let f = func() { };\nf == f;"),
                  Errors{"T-Eq 2:f == f"});
    }
}  // namespace Z::Mana::Tests
