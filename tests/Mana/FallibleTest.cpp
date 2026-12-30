#include <gtest/gtest.h>

#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }
    }  // namespace

    TEST(Prelude, OptionAndResult) {
        EXPECT_EQ(Program("let a = Some(1);").type("a"), "option<u32>");
        EXPECT_EQ(Program("let a = option::Some('c');").type("a"),
                  "option<char>");
        EXPECT_EQ(Program("let a : result<i32, bool> = Ok(1); let b = Err;")
                      .type("a"),
                  "result<i32, bool>");
        EXPECT_EQ(errors("let a : option<i32> = None; a = Some(2);"), Errors{});
        EXPECT_EQ(errors("let a = None;"), Errors{"T-Inst 1:None"});
        EXPECT_EQ(errors("let a = Ok(1);"), Errors{"T-Inst 1:Ok"});
        EXPECT_EQ(errors("let a = Some::<i32>(1);"),
                  Errors{"T-Turbofish 1:Some::<i32>"});
        EXPECT_EQ(errors("let a : option<i32> = Some(true);"),
                  Errors{"T-App 1:true"});
        EXPECT_EQ(errors("let a : result<i32, bool> = Some(1);"),
                  Errors{"T-Let 1:Some(1)"});
    }

    TEST(Prelude, NamesAreReserved) {
        EXPECT_EQ(errors("type option = i32;"), Errors{"U10 1:option"});
        EXPECT_EQ(errors("let None = func() { };"), Errors{"U10 1:None"});
        // In a block, a declaration hides it. The bare cases stay.
        EXPECT_EQ(errors("{ type option = i32; let a : option = 1;"
                         "Some(a); }"),
                  Errors{});
    }

    TEST(Prelude, Patterns) {
        EXPECT_EQ(Program("let f = func(a: result<i32, char>) {"
                          "if a when is Ok(v) => 'x'; when is Err(e) => e; "
                          "endif; };")
                      .type("f"),
                  "result<i32, char> -> char");
        EXPECT_EQ(errors("let f = func(a: option<option<i32>>) : i32 {"
                         "if a when is Some(Some(n)) => n;"
                         "when is Some(None) => 1; when is None => 2; endif; "
                         "};"),
                  Errors{});
        // Not exhaustive, so there is no value.
        EXPECT_EQ(errors("let f = func(a: option<option<i32>>) : i32 {\n"
                         "if a when is Some(Some(n)) => n;"
                         "when is None => 2; endif; };")
                      .size(),
                  1);
        EXPECT_EQ(errors("let f = func(a: option<i32>) {"
                         "if a is\nSome => 1; endif; };"),
                  Errors{"P-Ctor 2:Some"});
        EXPECT_EQ(errors("let f = func(a: option<i32>) {"
                         "if a is\nOk(b) => b; endif; };"),
                  Errors{"P-Ctor 2:Ok(b)"});
    }

    TEST(Prelude, ACaseIsNeverABinding) {
        EXPECT_EQ(errors("if 1 is None => 1; endif;"), Errors{"P-Ctor 1:None"});
    }

    TEST(Propagate, InAFunctionWithTheSameKindOfResult) {
        EXPECT_EQ(Program("let f = func(a: option<i32>) : option<char> {"
                          "let b = a?; Some('c'); };")
                      .type("b"),
                  "i32");
        EXPECT_EQ(errors("let f = func(a: result<i32, bool>)"
                         ": result<char, bool> { a?; Ok('c'); };"),
                  Errors{});
        // The result can be inferred.
        EXPECT_EQ(Program("let f = func(a: option<i32>) { let b = a?;"
                          "Some(b == 1); };")
                      .type("f"),
                  "option<i32> -> option<bool>");
        EXPECT_EQ(Program("let f = func<T, E>(a: result<T, E>)"
                          ": result<option<T>, E> { Ok(Some(a?)); };")
                      .errors(),
                  Errors{});
    }

    TEST(Propagate, Rejects) {
        EXPECT_EQ(errors("let f = func(a: option<i32>) : i32 {\na?; };"),
                  Errors{"T-TryOpt 2:a?"});
        EXPECT_EQ(errors("let f = func(a: option<i32>) : result<i32, bool> {\n"
                         "Ok(a?); };"),
                  Errors{"T-TryOpt 2:a?"});
        // The error is not converted.
        EXPECT_EQ(errors("let f = func(a: result<i32, u8>)"
                         ": result<i32, u16> {\nOk(a?); };"),
                  Errors{"T-TryRes 2:a?"});
        EXPECT_EQ(errors("let a : option<i32> = None;\na?;"),
                  Errors{"T-TryOpt 2:a?"});
        EXPECT_EQ(errors("let f = func(a: i32) : option<i32> {\na?; None; };"),
                  Errors{"T-TryOpt 2:a"});
        EXPECT_EQ(errors("let f = func(a) : option<i32> {\na?; };"),
                  Errors{"T-Let 2:a"});
    }

    TEST(Coalesce, HasTheTypeOfThePayload) {
        EXPECT_EQ(
            Program("let a : option<i64> = None; let b = a ?? 1;").type("b"),
            "i64");
        EXPECT_EQ(Program("let a : result<char, i32> = Err(1);"
                          "let b = a ?? 'c';")
                      .type("b"),
                  "char");
        EXPECT_EQ(Program("let b = None ?? 'c';").type("b"), "char");
        EXPECT_EQ(errors("let a : option<i32> = None; a ?? a ?? 1;"), Errors{});
        EXPECT_EQ(errors("let a : option<i64> = None;\na ?? true;"),
                  Errors{"T-Coalesce 2:true"});
        EXPECT_EQ(errors("1 ?? 2;"), Errors{"T-Coalesce 1:1"});
    }

    TEST(Unwrap, HasTheTypeOfThePayload) {
        EXPECT_EQ(Program("let a : option<i64> = None; let b = a!!;").type("b"),
                  "i64");
        EXPECT_EQ(
            Program("let a : result<i64, i32> = Ok(1); let b = a!!;").type("b"),
            "i64");
        EXPECT_EQ(errors("let a = 1;\na!!;"), Errors{"T-Unwrap 2:a"});
        // It is a value, not a place.
        EXPECT_EQ(errors("let a = Some(1);\na!! = 2;"),
                  Errors{"T-Assign 2:a!!"});
    }
}  // namespace Z::Mana::Tests
