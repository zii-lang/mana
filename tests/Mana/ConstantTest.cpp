#include <gtest/gtest.h>

#include <Z/Mana/Session.hpp>
#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        std::string show(const Check::ConstantValue& constant) {
            return std::visit(
                []<typename T>(const T& value) -> std::string {
                    if constexpr (std::is_same_v<T, Check::Integer>) {
                        return (value.is_negative ? "-" : "") +
                               std::to_string(value.magnitude);
                    } else if constexpr (std::is_same_v<T, bool>) {
                        return value ? "true" : "false";
                    } else if constexpr (std::is_same_v<T, double>) {
                        return std::to_string(value);
                    } else if constexpr (std::is_same_v<T, char>) {
                        return std::string(1, value);
                    } else if constexpr (std::is_same_v<T, std::string>) {
                        return value;
                    } else if constexpr (std::is_same_v<T, Check::EnumValue>) {
                        return "#" + std::to_string(value.member);
                    } else if constexpr (std::is_same_v<T,
                                                        Check::StructValue>) {
                        std::string out = "{";
                        for (const auto& field: value.fields) {
                            if (out.size() > 1) out += " ";
                            out += show(field);
                        }
                        return out + "}";
                    } else if constexpr (std::is_same_v<T,
                                                        Check::VariantValue>) {
                        std::string out = "#" + std::to_string(value.item);
                        for (const auto& part: value.payload) {
                            out += " " + show(part);
                        }
                        return out;
                    } else {
                        std::string out = "[";
                        for (const auto& element: value.elements) {
                            if (out.size() > 1) out += " ";
                            out += show(element);
                        }
                        return out + "]";
                    }
                },
                constant.value);
        }

        /// The value of `text` as a constant of the type, or the errors.
        std::string value(std::string type, std::string text,
                          std::string before = "") {
            const Program program(before + "let const x : " + type + " = " +
                                  text + ";");
            std::string   out;
            for (const auto& error: program.errors()) out += error + ";";
            if (!out.empty()) return out;
            return show(*program.tree().constants.begin()->second.value);
        }
    }  // namespace

    TEST(Constant, IntegerArithmetic) {
        EXPECT_EQ(value("i32", "2 + 3 * 4"), "14");
        EXPECT_EQ(value("i32", "2 - 5"), "-3");
        EXPECT_EQ(value("i32", "-7 / 2"), "-3");
        EXPECT_EQ(value("i32", "-7 % 2"), "-1");
        EXPECT_EQ(value("i32", "7 % -2"), "1");
        EXPECT_EQ(value("i32", "-3 + 5"), "2");
        EXPECT_EQ(value("i32", "-(3 - 5)"), "2");
        EXPECT_EQ(value("i64", "-9223372036854775807 - 1"),
                  "-9223372036854775808");
        EXPECT_EQ(value("u64", "18446744073709551615 - 1"),
                  "18446744073709551614");
    }

    TEST(Constant, PanicsAreErrors) {
        EXPECT_EQ(value("u8", "255 + 1"), "K28 1:255 + 1;");
        EXPECT_EQ(value("u8", "1 - 2"), "K28 1:1 - 2;");
        EXPECT_EQ(value("i8", "64 * 2"), "K28 1:64 * 2;");
        EXPECT_EQ(value("u64", "18446744073709551615 + 1"),
                  "K28 1:18446744073709551615 + 1;");
        EXPECT_EQ(value("u64", "18446744073709551615 * 2"),
                  "K28 1:18446744073709551615 * 2;");
        EXPECT_EQ(value("i32", "1 / 0"), "K28 1:1 / 0;");
        EXPECT_EQ(value("i32", "1 % 0"), "K28 1:1 % 0;");
        EXPECT_EQ(value("i8", "-128 / -1"), "K28 1:-128 / -1;");
        // The quotient does not fit, but the remainder does.
        EXPECT_EQ(value("i8", "-128 % -1"), "0");
        EXPECT_EQ(value("i8", "-(-128)"), "K28 1:-(-128);");
        EXPECT_EQ(value("i32", "[1, 2][2]"), "K28 1:[1, 2][2];");
    }

    TEST(Constant, Bits) {
        EXPECT_EQ(value("u8", "0xF0 | 0x0F"), "255");
        EXPECT_EQ(value("i8", "-1 & 0x0F"), "15");
        EXPECT_EQ(value("i8", "-1 ^ 1"), "-2");
        EXPECT_EQ(value("u8", "~1"), "254");
        EXPECT_EQ(value("i8", "~1"), "-2");
        EXPECT_EQ(value("bool", "true ^ true"), "false");
    }

    TEST(Constant, Shifts) {
        // The bits that are shifted out are lost, without a panic (EC2).
        EXPECT_EQ(value("u8", "255 << 4"), "240");
        EXPECT_EQ(value("i8", "1 << 7"), "-128");
        EXPECT_EQ(value("i8", "-128 >> 7"), "-1");
        EXPECT_EQ(value("i8", "-128 >> 0"), "-128");
        EXPECT_EQ(value("u8", "128 >> 7"), "1");
        EXPECT_EQ(value("i64", "-1 >> 63"), "-1");
        EXPECT_EQ(value("u8", "1 << 8"), "K28 1:1 << 8;");
        EXPECT_EQ(value("i8", "1 << -1"), "K28 1:1 << -1;");
    }

    TEST(Constant, Floats) {
        EXPECT_EQ(value("f64", "1.5 * 2.0"), "3");
        EXPECT_EQ(value("f64", "1.0 / 0.0"), "inf");
        EXPECT_EQ(value("bool", "0.0 / 0.0 == 0.0 / 0.0"), "false");
        EXPECT_EQ(value("bool", "0.0 / 0.0 >= 0.0"), "false");
        EXPECT_EQ(value("bool", "0.0 == -0.0"), "true");
        EXPECT_EQ(value("f64", "1e999"), "inf");
        EXPECT_EQ(value("f64", "1e-999"), "0");
        EXPECT_EQ(value("f64", "100.0e-999"), "0");

        // An `f32` is rounded after each operation.
        const Program program(
            "let const a : f32 = 0.1; let const b : f32 = 0.1 + 0.2;");
        EXPECT_EQ(program.errors(), Errors{});
        for (const auto& [id, constant]: program.tree().constants) {
            const auto x = std::get<double>(constant.value->value);
            EXPECT_EQ(x, static_cast<double>(static_cast<float>(x)));
        }
    }

    TEST(Constant, Comparisons) {
        EXPECT_EQ(value("bool", "1 < 2 && 2 <= 2 && 3 > 2 && 2 >= 3"), "false");
        EXPECT_EQ(value("bool", "-2 < -1 && -1 < 0"), "true");
        EXPECT_EQ(value("bool", "'a' < 'b' && 'a' != 'b'"), "true");
        EXPECT_EQ(value("bool", "true == false"), "false");
    }

    TEST(Constant, LogicSkipsItsRightSide) {
        EXPECT_EQ(value("bool", "false && 1 / 0 == 1"), "false");
        EXPECT_EQ(value("bool", "true || 1 / 0 == 1"), "true");
        EXPECT_EQ(value("bool", "true && 1 / 0 == 1"), "K28 1:1 / 0;");
    }

    TEST(Constant, OtherValues) {
        EXPECT_EQ(value("char", "'x'"), "x");
        EXPECT_EQ(value("str", "\"text\""), "text");
        EXPECT_EQ(value("i32[2]", "[1 + 1, 3]"), "[2 3]");
        EXPECT_EQ(value("i32", "[[1, 2], [3, 4]][1][0]"), "3");
    }

    TEST(Constant, ConstantsUseEachOther) {
        const Program program(
            "let const a = b + 1; let const b : i64 = c * 2; let const c "
            ": i64 = 20;");
        EXPECT_EQ(program.errors(), Errors{});
        // A mistake is reported where it is, and not again at each use.
        EXPECT_EQ(
            Program("let const a = b + 1;\nlet const b = 1 / 0;").errors(),
            Errors{"K28 2:1 / 0"});
    }

    TEST(Constant, ArraySizes) {
        EXPECT_EQ(Program("let const n : usize = 2; let x : i32[n * 2 + 1];")
                      .type("x"),
                  "i32[5]");
        EXPECT_EQ(Program("type t = i32[n]; let const n : usize = 3;"
                          "let x : t;")
                      .type("x"),
                  "i32[3]");
        // A constant of a block, whose type the size decides.
        EXPECT_EQ(Program("{ let const n = 4; let x : i32[n]; }").type("x"),
                  "i32[4]");
    }

    TEST(Constant, ArraySizesMustBeConstant) {
        EXPECT_EQ(Program("let n : usize = 1;\nlet a : i32[n];").errors(),
                  Errors{"K13 2:n"});
        EXPECT_EQ(Program("{ let n = 1; let const m = n;\nlet a : i32[m]; }")
                      .errors(),
                  Errors{"K13 1:n"});
        EXPECT_EQ(Program("let a : i32[true];").errors(), Errors{"K13 1:true"});
        EXPECT_EQ(Program("let a : i32[-1];").errors(), Errors{"L7 1:-1"});
        EXPECT_EQ(Program("let a : i32[1 - 2];").errors(),
                  Errors{"K28 1:1 - 2"});
        // Without an annotation a constant is a `u32` (L1), not a `usize`.
        EXPECT_EQ(Program("let const n = 1;\nlet a : i32[n];").errors(),
                  Errors{"K13 2:n"});
    }

    TEST(Constant, AConstantAndATypeCannotNeedEachOther) {
        EXPECT_EQ(Program("let const n : t = [1];\ntype t = usize[n[0]];")
                      .errors()
                      .size(),
                  1);
    }

    TEST(Constant, AChainOfConstantsIsComputedOnce) {
        // Computing each use again would take 2^60 steps.
        std::string text = "{ let const c0 = 1;";
        for (int i = 1; i <= 60; ++i) {
            const auto last = "c" + std::to_string(i - 1);
            text += "let const c" + std::to_string(i) + " = " + last + " & " +
                    last + ";";
        }
        text += "let x : i32[c60]; }";
        const Program program(text);
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("x"), "i32[1]");
    }
    TEST(Constant, DeclaredTypes) {
        const std::string types =
            "type e = enum { A, B };"
            "type v = vari { U, P(i32, bool), F { a: i32, b: char } };"
            "type p = struct { x: i32, y: i32 = 1 + 1, z: e = e::B };\n";
        EXPECT_EQ(value("e", "e::B", types), "#1");
        EXPECT_EQ(value("bool", "e::B == e::B", types), "true");
        EXPECT_EQ(value("bool", "e::A != e::A", types), "false");
        EXPECT_EQ(value("v", "v::U", types), "#0");
        EXPECT_EQ(value("v", "v::P(1 + 2, true)", types), "#1 3 true");
        // In the order of the declaration.
        EXPECT_EQ(value("v", "v::F { b: 'c', a: 1 }", types), "#2 1 c");
        EXPECT_EQ(value("p", "p { x: 1 }", types), "{1 2 #1}");
        EXPECT_EQ(value("p", "p { z: e::A, x: 1, y: 3 }", types), "{1 3 #0}");
        EXPECT_EQ(value("i32", "p { x: 1 }.y", types), "2");
        // The size of an array, also in the function that declares the type.
        EXPECT_EQ(Program("type q = struct { n: usize = 3 };"
                          "let f = func() {"
                          "    type r = struct { n: usize = q { }.n + 1 };"
                          "    let a : u8[r { }.n];"
                          "};")
                      .type("a"),
                  "u8[4]");
    }

    TEST(Constant, DefaultValuesThatAreNotConstant) {
        const std::string types =
            "let f = func() : usize { 1; };"
            "type p = struct { a: usize = f(), b: usize = 1 / 0,"
            "                  c: usize = 2 };\n";
        // Only a constant evaluates them.
        EXPECT_EQ(Program(types + "let x = p { };").errors(), Errors{});
        EXPECT_EQ(Program(types + "let x : u8[p { a: 1, b: 1 }.c];").errors(),
                  Errors{});
        EXPECT_EQ(Program(types + "let x : u8[p { b: 1 }.c];").errors(),
                  Errors{"K13 1:f()"});
        EXPECT_EQ(Program(types + "let x : u8[p { a: 1 }.c];").errors(),
                  Errors{"K28 1:1 / 0"});
        // `x` is then a variable, which a function does not see.
        EXPECT_EQ(Program(types + "let const x = p { };"
                                  "let g = func() { x; };")
                      .errors()
                      .size(),
                  1);
    }

    TEST(Constant, CyclesThroughTypesAreReported) {
        EXPECT_EQ(Program("type p = struct { a: usize = p { }.a };\n"
                          "let x : u8[p { }.a];")
                      .errors(),
                  Errors{"K13 1:p { }.a"});
        EXPECT_EQ(Program("type p = struct { n: usize = c.n };\n"
                          "let const c = p { };")
                      .errors()
                      .size(),
                  1);
        EXPECT_EQ(Program("type p =\nstruct { a: u8[p { }.b], b: usize = 1 };")
                      .errors(),
                  Errors{"K13 1:p"});
    }

    TEST(Constant, AWrongTypeGivesNoValue) {
        EXPECT_EQ(Program("let const n : x[1] = [true];\n"
                          "let a : u8[n[0] + 1]; let b : u8[n[0]];")
                      .errors(),
                  Errors{"WF-Named 1:x"});
        EXPECT_EQ(Program("type p = struct { a: x };\n"
                          "let b : u8[p { a: true }.a + 1];")
                      .errors(),
                  Errors{"WF-Named 1:x"});
    }
}  // namespace Z::Mana::Tests
