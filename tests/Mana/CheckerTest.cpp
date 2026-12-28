#include <gtest/gtest.h>

#include <Z/Mana/Session.hpp>
#include <string>
#include <string_view>

#include "Support.hpp"

namespace Z::Mana::Tests {
    namespace {
        /// Checks `text` as a `main.z`.
        class Program {
           private:
            Zirsakht::Source::SourceManager m_sources;
            std::string                     m_text;
            Session                         m_session;
            PackageId                       m_id{};

           public:
            explicit Program(std::string text) : m_text(std::move(text)) {
                PackageInput input;
                input.name = "app";
                input.main = parse(m_sources, m_text);
                m_id       = m_session.check_package(std::move(input));
            }

            Errors errors() const {
                return list(m_text, m_session.diagnostics());
            }

            const Check::TypedModule& tree() const {
                return m_session.package(m_id).main;
            }

            /// The type of the last variable or constant with this name.
            std::string type(std::string_view name) const {
                const auto& package = m_session.package(m_id);
                std::string out     = "<no such name>";
                for (std::uint32_t i = 0; i < package.main_names.locals.size();
                     ++i) {
                    const auto& local = package.main_names.locals[i];
                    if (m_session.names().text(local.name) == name) {
                        out = m_session.describe(
                            package.main.main.locals.at(LocalId{i}).type);
                    }
                }
                for (const auto& [id, constant]: package.main.constants) {
                    if (m_session.names().text(
                            m_session.declaration(id).name) == name) {
                        out = m_session.describe(constant.type);
                    }
                }
                return out;
            }
        };

        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }

        /// The type of `x`, in a program without errors.
        std::string type_of_x(std::string text) {
            const Program program(std::move(text));
            EXPECT_EQ(program.errors(), Errors{});
            return program.type("x");
        }
    }  // namespace

    // Literals

    TEST(Checker, LiteralsHaveDefaultTypes) {
        EXPECT_EQ(type_of_x("let x = 1;"), "u32");
        EXPECT_EQ(type_of_x("let x = -1;"), "i32");
        EXPECT_EQ(type_of_x("let x = 1.5;"), "f64");
        EXPECT_EQ(type_of_x("let x = 1e3;"), "f64");
        EXPECT_EQ(type_of_x("let x = 0xE1;"), "u32");
        EXPECT_EQ(type_of_x("let x = true;"), "bool");
        EXPECT_EQ(type_of_x("let x = 'a';"), "char");
        EXPECT_EQ(type_of_x("let x = \"a\";"), "str");
        EXPECT_EQ(type_of_x("let x = [1, 2];"), "u32[2]");
    }

    TEST(Checker, LiteralsTakeTheExpectedType) {
        EXPECT_EQ(errors("let a : u8 = 1; let b : i64 = -1; let c : f32 = 1.5;"
                         "let d : i8[2] = [1, -1];"),
                  Errors{});
        EXPECT_EQ(errors("let a : f32 = 1;"), Errors{"T-Let 1:1"});
        EXPECT_EQ(errors("let a : i32 = 1.5;"), Errors{"T-Let 1:1.5"});
        EXPECT_EQ(errors("let a : u8 = -1;"), Errors{"L7 1:-1"});
        EXPECT_EQ(errors("let a : u8 = 1;\na + -1;"), Errors{"L7 2:-1"});
    }

    TEST(Checker, IntegerRanges) {
        EXPECT_EQ(errors("let a : u8 = 255; let b : i8 = 127;"
                         "let c : i8 = -128; let d : u8 = 0b11111111;"
                         "let e : u64 = 18446744073709551615;"
                         "let f : i64 = -9223372036854775808;"
                         "let g : u16 = 0o177777;"),
                  Errors{});
        EXPECT_EQ(errors("let a : u8 = 256;"), Errors{"L2 1:256"});
        EXPECT_EQ(errors("let a : i8 = 128;"), Errors{"L2 1:128"});
        EXPECT_EQ(errors("let a : i8 = -129;"), Errors{"L6 1:-129"});
        EXPECT_EQ(errors("let a = 4294967296;"), Errors{"L2 1:4294967296"});
        EXPECT_EQ(errors("let a = -3000000000;"), Errors{"L6 1:-3000000000"});
        EXPECT_EQ(errors("let a : u64 = 18446744073709551616;"),
                  Errors{"L2 1:18446744073709551616"});
        EXPECT_EQ(errors("let a : i64 = 9223372036854775808;"),
                  Errors{"L2 1:9223372036854775808"});
    }

    TEST(Checker, CharactersHoldOneByte) {
        EXPECT_EQ(errors("''; 'a'; '\\n'; '\\0'; '\\'';"), Errors{});
        EXPECT_EQ(errors("'é';"), Errors{"S2 1:'é'"});
    }

    TEST(Checker, StringsAreStoredWithoutEscapes) {
        const Program program(R"("a\n\"\\";)");
        EXPECT_EQ(program.errors(), Errors{});
        const auto& literal = std::get<Check::StringLiteral>(
            program.tree().main.expressions.at(0).node);
        EXPECT_EQ(literal.value, "a\n\"\\");
    }

    TEST(Checker, NullNeedsAType) {
        EXPECT_EQ(errors("let p : *i32 = null; let q : const *i32 = null;"
                         "p == null; null == q;"),
                  Errors{});
        EXPECT_EQ(errors("let p = null;"), Errors{"N1 1:null"});
        EXPECT_EQ(errors("let n : i32 = null;"), Errors{"T-Let 1:null"});
        EXPECT_EQ(type_of_x("{ let n : i32 = 1; let x = null; x = &>n; }"),
                  "*i32");
    }

    TEST(Checker, ArrayElementsHaveOneType) {
        EXPECT_EQ(type_of_x("let a : i8 = 1; let x = [1, a, -1];"), "i8[3]");
        EXPECT_EQ(errors("[1,\ntrue];"), Errors{"T-Array 2:true"});
        EXPECT_EQ(errors("let a : i32[2] = [1];"), Errors{"T-Let 1:[1]"});
        EXPECT_EQ(errors("let a = [];"), Errors{"T-Array 1:[]"});
        EXPECT_EQ(errors("let a : i32[0] = [];"), Errors{});
        EXPECT_EQ(type_of_x("let m = 1; let const c = m;"
                            "let x = [&>m, &>c];"),
                  "(const *u32)[2]");
    }

    // Variables

    TEST(Checker, ALaterUseDecidesTheType) {
        EXPECT_EQ(type_of_x("{ let x; x = true; }"), "bool");
        EXPECT_EQ(type_of_x("{ let x = 1; let b : i64 = x; }"), "i64");
        EXPECT_EQ(errors("{ let x; }"), Errors{"T-Let 1:x"});
        EXPECT_EQ(errors("{ let x;\nx = 1;\nx = true; }"),
                  Errors{"T-Assign 3:true"});
        // x would be a pointer to itself.
        EXPECT_EQ(errors("{ let x;\nx = &>x; }"), Errors{"T-Assign 2:&>x"});
    }

    TEST(Checker, ATopLevelStatementDecidesItsOwnTypes) {
        EXPECT_EQ(errors("let x;\nx = 5;"), Errors{"T-Let 1:x"});
        EXPECT_EQ(errors("let p = null;\nlet n = 1;\np = &>n;"),
                  Errors{"N1 1:null"});
        // The literal takes its default at the end of its statement.
        EXPECT_EQ(type_of_x("let x = 1;"), "u32");
        EXPECT_EQ(errors("let a = 1;\nlet b : i64 = a;"), Errors{"T-Let 2:a"});
        // A block is one statement.
        EXPECT_EQ(errors("{ let x; { x = 5; } }"), Errors{});
    }

    TEST(Checker, LetConstNeedsAValue) {
        EXPECT_EQ(errors("let const x;"), Errors{"M1 1:x"});
        EXPECT_EQ(errors("let const x : i32;"), Errors{"M1 1:x"});
    }

    TEST(Checker, AnArrayWithoutAValueNeedsEmptyElements) {
        EXPECT_EQ(errors("let a : i32[2]; let b : bool[2][3]; let c : char[1];"
                         "let p : *i32; let s : str;"),
                  Errors{});
        EXPECT_EQ(errors("let a : (*i32)[2];"), Errors{"S5 1:a"});
        EXPECT_EQ(errors("let a : str[2][2];"), Errors{"S5 1:a"});
    }

    TEST(Checker, AnInitializerMustFitTheAnnotation) {
        EXPECT_EQ(errors("let a : bool = 1;"), Errors{"T-Let 1:1"});
        EXPECT_EQ(errors("let a : i32 = 1;\nlet b : i64 = a;"),
                  Errors{"T-Let 2:a"});
        EXPECT_EQ(errors("let _ : bool = 1;"), Errors{"T-Let 1:1"});
    }

    // Types

    TEST(Checker, AliasesAreTransparent) {
        EXPECT_EQ(type_of_x("type t = *u; type u = i32; let x : t;"), "*i32");
        EXPECT_EQ(errors("type a = b;\ntype b = a;"), Errors{"K6 1:a"});
        EXPECT_EQ(errors("type a = *a;\nlet x : a;"), Errors{"K6 1:a"});
    }

    TEST(Checker, NominalTypesAreDistinct) {
        const std::string types =
            "type a = struct { n: i32 }; type b = struct { n: i32 };\n";
        EXPECT_EQ(errors(types + "let x : a; let y : a = x;"), Errors{});
        EXPECT_EQ(errors(types + "let x : a; let y : b = x;"),
                  Errors{"T-Let 2:x"});
    }

    TEST(Checker, TypesWithoutParametersTakeNoArguments) {
        EXPECT_EQ(errors("let a : i32<u8> = 1;"), Errors{"WF-Named 1:i32<u8>"});
    }

    // Operators

    TEST(Checker, Arithmetic) {
        EXPECT_EQ(type_of_x("let a : i64 = 1; let x = 2 * a + 1;"), "i64");
        EXPECT_EQ(type_of_x("let x = 1.5 / 2.0;"), "f64");
        EXPECT_EQ(errors("true + false;"), Errors{"T-Arith 1:true + false"});
        EXPECT_EQ(errors("1 +\n1.5;"), Errors{"T-Arith 2:1.5"});
        EXPECT_EQ(errors("let a : i32 = 1; let b : i64 = 1;\na + b;"),
                  Errors{"T-Arith 2:b"});
    }

    TEST(Checker, BitsAndShifts) {
        EXPECT_EQ(type_of_x("let x = true ^ false;"), "bool");
        EXPECT_EQ(type_of_x("let a : u8 = 1; let x = a << 1 | 2;"), "u8");
        EXPECT_EQ(errors("1.5 & 2.5;"), Errors{"T-Bit 1:1.5 & 2.5"});
        EXPECT_EQ(errors("true << false;"), Errors{"T-Shift 1:true << false"});
        EXPECT_EQ(errors("~1;"), Errors{});
        EXPECT_EQ(errors("~true;"), Errors{"T-BitNot 1:~true"});
    }

    TEST(Checker, Comparisons) {
        EXPECT_EQ(type_of_x("let x = 1 < 2;"), "bool");
        EXPECT_EQ(errors("'a' < 'b'; 'a' == 'b'; true == false;"), Errors{});
        EXPECT_EQ(errors("true < false;"), Errors{"T-Ord 1:true < false"});
        EXPECT_EQ(errors("\"a\" == \"b\";"), Errors{"T-Eq 1:\"a\" == \"b\""});

        const std::string types =
            "type e = enum { A }; type s = struct { n: i32 };\n";
        EXPECT_EQ(errors(types + "let a : e; a == a;"), Errors{});
        EXPECT_EQ(errors(types + "let a : s; a == a;"),
                  Errors{"T-Eq 2:a == a"});
    }

    TEST(Checker, PointersOfBothKindsCompare) {
        EXPECT_EQ(errors("let a = 1; let p = &>a; let q = const &>a;"
                         "p == q; q != p;"),
                  Errors{});
        EXPECT_EQ(errors("let a = 1; let b = true;\n&>a == &>b;"),
                  Errors{"T-Eq 2:&>b"});
    }

    TEST(Checker, Logic) {
        EXPECT_EQ(type_of_x("let x = !true && false || true;"), "bool");
        EXPECT_EQ(errors("1 && true;"), Errors{"T-Logic 1:1"});
        EXPECT_EQ(errors("!1;"), Errors{"T-Not 1:1"});
    }

    TEST(Checker, NegationIsCheckedAfterDefaults) {
        // K22
        EXPECT_EQ(errors("let a = 1;\nlet b = -a;"), Errors{"T-Neg 2:-a"});
        EXPECT_EQ(errors("{ let a = 1; let b : i32 = -a; }"), Errors{});
        EXPECT_EQ(errors("-(1);"), Errors{"T-Neg 1:-(1)"});
        EXPECT_EQ(errors("-1.5; let a : f32; -a;"), Errors{});
    }

    TEST(Checker, IncrementNeedsAnIntegerPlace) {
        EXPECT_EQ(type_of_x("let a : i8; let x = a++; ++a; --a; a--;"), "i8");
        EXPECT_EQ(errors("1++;"), Errors{"T-Incr 1:1"});
        EXPECT_EQ(errors("let a = 1.5;\na++;"), Errors{"T-Incr 2:a++"});
        EXPECT_EQ(errors("let const a = 1;\n++a;"), Errors{"M1 2:a"});
    }

    // Places

    TEST(Checker, AddressOf) {
        EXPECT_EQ(type_of_x("let a : i32; let x = &>a;"), "*i32");
        EXPECT_EQ(type_of_x("let a : i32; let x = const &>a;"), "const *i32");
        EXPECT_EQ(type_of_x("let a : i32; let const c = a; let x = &>c;"),
                  "const *i32");
        EXPECT_EQ(type_of_x("let a : i32[2]; let x = &>a[0];"), "*i32");
        EXPECT_EQ(type_of_x("let a : i32; let p = &>a; let x = &>*>p;"),
                  "*i32");
        EXPECT_EQ(errors("&>1;"), Errors{"K17 1:1"});
    }

    TEST(Checker, Dereference) {
        EXPECT_EQ(type_of_x("let p : * *i32; let x = *>*>p;"), "i32");
        EXPECT_EQ(errors("let a = 1;\n*>a;"), Errors{"P-Deref 2:a"});
        EXPECT_EQ(errors("{ let p;\n*>p = 1;\np = null; }"),
                  Errors{"T-Let 2:p"});
    }

    TEST(Checker, Indexing) {
        EXPECT_EQ(type_of_x("let a : bool[2]; let x = a[0];"), "bool");
        EXPECT_EQ(type_of_x("let a : bool[2]; let p = &>a; let x = p[0];"),
                  "bool");
        EXPECT_EQ(type_of_x("let x = [1.5, 2.5][1];"), "f64");
        EXPECT_EQ(errors("let a : i32[2]; let i : i32;\na[i];"),
                  Errors{"P-Index 2:i"});
        EXPECT_EQ(errors("let a = 1;\na[0];"), Errors{"P-Index 2:a"});
        // One pointer only (K8).
        EXPECT_EQ(errors("let p : * *i32[2];\np[0];"), Errors{"P-Index 2:p"});
    }

    TEST(Checker, IndexingThroughAPointerIsWrittenOut) {
        const Program program("let p : *i32[2]; p[0];");
        EXPECT_EQ(program.errors(), Errors{});
        const auto& body = program.tree().main;
        const auto& index =
            std::get<Check::IndexExpression>(body.expressions.back().node);
        EXPECT_TRUE(
            std::holds_alternative<Check::Dereference>(body[index.array].node));
        EXPECT_EQ(body.expressions.back().place, Types::Mutability::Mut);
    }

    // Assignment

    TEST(Checker, AssignmentNeedsAWritablePlace) {
        EXPECT_EQ(errors("let a = 1; a = 2; let b : i32[2]; b[0] = 1;"
                         "let p = &>b; p[1] = 2; let q = &>a; *>q = 3;"),
                  Errors{});
        EXPECT_EQ(errors("1 = 2;"), Errors{"T-Assign 1:1"});
        EXPECT_EQ(errors("let const a = 1;\na = 2;"), Errors{"M1 2:a"});
        EXPECT_EQ(errors("let const a = [1];\na[0] = 2;"), Errors{"M1 2:a[0]"});
        EXPECT_EQ(errors("let a = 1; let p = const &>a;\n*>p = 2;"),
                  Errors{"M2 2:*>p"});
        EXPECT_EQ(errors("let p : const *i32[2];\np[0] = 2;"),
                  Errors{"M2 2:p[0]"});
    }

    TEST(Checker, ConstIsShallow) {
        // M7: the pointers are read-only, and what they point to is not.
        EXPECT_EQ(errors("let a = 1; let const p = &>a; *>p = 2;"), Errors{});
    }

    TEST(Checker, AssignmentIsUnit) {
        EXPECT_EQ(type_of_x("let a = 1; let x = (a = 2);"), "unit");
        EXPECT_EQ(errors("let a = 1; let b = 1;\na = b = 0;"),
                  Errors{"T-Assign 2:b = 0"});
    }

    TEST(Checker, CompoundAssignment) {
        EXPECT_EQ(errors("let a : i8 = 1; a += 1; a <<= 2; let b = true;"
                         "b &= false;"),
                  Errors{});
        EXPECT_EQ(errors("let a = true;\na += false;"),
                  Errors{"T-Arith 2:a += false"});
        EXPECT_EQ(errors("let a = 1;\na += true;"), Errors{"T-Arith 2:true"});
        EXPECT_EQ(errors("1 += 1;"), Errors{"T-CompAssign 1:1"});
    }

    TEST(Checker, MutablePointersConvertToConst) {
        EXPECT_EQ(errors("let a : i32; let p : const *i32 = &>a; p = &>a;"),
                  Errors{});
        EXPECT_EQ(errors("let a : i32; let c = const &>a;\nlet p : *i32 = c;"),
                  Errors{"T-Let 2:c"});
        // Only at the outermost pointer (M6).
        EXPECT_EQ(errors("let p : *i32;\nlet q : * const *i32 = &>p;"),
                  Errors{"T-Let 2:&>p"});
        EXPECT_EQ(errors("let a : i32;"
                         "let p : (const *i32)[2] = [&>a, null];"),
                  Errors{});
    }

    TEST(Checker, TheConstConversionIsWrittenOut) {
        const Program program("let a : i32; let p : const *i32 = &>a;");
        const auto&   last = program.tree().main.expressions.back();
        EXPECT_TRUE(std::holds_alternative<Check::ConstConversion>(last.node));
    }

    // Constants

    TEST(Checker, ConstantsAreCheckedInAnyOrder) {
        const Program program("let const x = y * 2; let const y : i64 = 4;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("x"), "i64");
        EXPECT_EQ(program.tree().constants.size(), 2);

        // A constant is final before its uses are checked.
        EXPECT_EQ(errors("let const n = 1;\nlet a : i64 = n;"),
                  Errors{"T-Let 2:n"});
    }

    TEST(Checker, AConstantCannotDependOnItself) {
        EXPECT_EQ(errors("let const a = b;\nlet const b = a;"),
                  Errors{"K28 2:a"});
    }

    // Blocks and errors

    TEST(Checker, BlocksAreChecked) {
        EXPECT_EQ(errors("{ let a = 1;\na = true; }"),
                  Errors{"T-Assign 2:true"});
        const Program program("{ let a = 1; a; }");
        ASSERT_EQ(program.tree().main_statements.size(), 1);
        const auto& block = std::get<Check::BlockStatement>(
            program.tree().main[program.tree().main_statements[0]].node);
        EXPECT_EQ(block.statements.size(), 2);
    }

    TEST(Checker, OneMistakeIsReportedOnce) {
        EXPECT_EQ(errors("let a = missing;\nlet b : i32 = a + 1;\n-a;\n"
                         "a[0] = *>a;\na++;\n[a, 1];\n&>a;\n!a;"),
                  Errors{"T-Var 1:missing"});
        EXPECT_EQ(errors("let a : missing;\na = 1;\na = true;"),
                  Errors{"WF-Named 1:missing"});
        EXPECT_EQ(errors("let a = 1 + true;\nlet b : i32 = a;"),
                  Errors{"T-Arith 1:true"});
    }

    TEST(Checker, WhatIsNotCheckedYetIsReported) {
        for (const auto* text: {"let f = func() { };", "if true => 1; endif;",
                                "return;", "let a : i32[1 + 1];"}) {
            EXPECT_EQ(errors(text).size(), 1) << text;
        }
    }
}  // namespace Z::Mana::Tests
