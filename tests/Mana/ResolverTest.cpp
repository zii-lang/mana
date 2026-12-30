#include <gtest/gtest.h>

#include <Z/Mana/Collect/Resolver.hpp>
#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "Support.hpp"

namespace Z::Mana::Tests {
    namespace {
        /// Resolves the names of `text` as a `main.z`.
        class Program {
           private:
            Zirsakht::Source::SourceManager m_sources;
            std::string                     m_text;
            ParsedFile                      m_file;
            Context                         m_context;
            Collect::Resolution             m_names;

           public:
            explicit Program(std::string text) :
                m_text(std::move(text)), m_file(parse(m_sources, m_text)),
                m_names(Collect::resolve_main(m_file, m_context)) {
            }

            const std::vector<Diagnostic>& diagnostics() const {
                return m_context.diagnostics;
            }

            std::string at(const Span& span) const {
                return locate(m_text, span);
            }

            /// Each diagnostic as "rule line:source".
            Errors errors() const {
                return list(m_text, m_context.diagnostics);
            }

            /// Where the thing is declared that the n-th `name` in the source
            /// refers to, as "line:name".
            std::string target(std::string_view name, std::size_t n) const {
                std::vector<std::pair<std::size_t, Collect::Entity>> found;
                for (const auto& [node, entity]: m_names.names) {
                    const auto range = node->location();
                    if (std::string_view(m_text).substr(
                            range.begin, range.end - range.begin) == name) {
                        found.emplace_back(range.begin, entity);
                    }
                }
                std::ranges::sort(
                    found, {}, [](const auto& entry) { return entry.first; });
                if (n >= found.size()) return "<no such name>";

                const auto& entity = found[n].second;
                if (const auto* local = std::get_if<LocalId>(&entity)) {
                    return this->at(m_names.locals[local->value].span);
                }
                if (const auto* id = std::get_if<DeclId>(&entity)) {
                    const auto& span = m_context.declarations[id->value].span;
                    return span ? this->at(*span) : "<built-in>";
                }
                return std::holds_alternative<TypeId>(entity) ? "<prelude>"
                                                              : "<unresolved>";
            }
        };

        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }
    }  // namespace

    // Variables

    TEST(Resolver, AVariableIsVisibleAfterItsLet) {
        const Program program("let a = 1;\nlet b = a;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("a", 1), "1:a");
    }

    TEST(Resolver, UnknownNames) {
        EXPECT_EQ(errors("let b = a;\nlet a = 1;"), Errors{"T-Var 1:a"});
        EXPECT_EQ(errors("let a = a;"), Errors{"T-Var 1:a"});
        EXPECT_EQ(errors("let a : missing = 1;"), Errors{"WF-Named 1:missing"});
        EXPECT_EQ(errors("missing::x;"), Errors{"WF-Named 1:missing"});
    }

    TEST(Resolver, ALaterLetHidesAnEarlierOne) {
        const Program program("let x = 1;\nlet x = x;\nx;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("x", 2), "1:x");
        EXPECT_EQ(program.target("x", 3), "2:x");
    }

    TEST(Resolver, ABlockEndsItsVariables) {
        const Program program("let x = 1;\n{ let x = 2; x; }\nx;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("x", 2), "2:x");
        EXPECT_EQ(program.target("x", 3), "1:x");

        EXPECT_EQ(errors("{ let y = 1; }\ny;"), Errors{"T-Var 2:y"});
    }

    TEST(Resolver, UnderscoreBindsNothing) {
        EXPECT_EQ(errors("let _ = 1;\nlet _ = 2;"), Errors{});
        EXPECT_EQ(errors("let _ = 1;\n_;"), Errors{"T-Var 2:_"});
    }

    TEST(Resolver, EveryKindOfExpressionIsVisited) {
        EXPECT_EQ(
            errors("[a1];\n(a2);\na3 + a4;\na5 = a6;\n-a7;\na8++;\n"
                   "a9(b1);\nb2[b3];\nb4.field;\n"
                   "let f = func() { return b5; };"),
            (Errors{"T-Var 1:a1", "T-Var 2:a2", "T-Var 3:a3", "T-Var 3:a4",
                    "T-Var 4:a5", "T-Var 4:a6", "T-Var 5:a7", "T-Var 6:a8",
                    "T-Var 7:a9", "T-Var 7:b1", "T-Var 8:b2", "T-Var 8:b3",
                    "T-Var 9:b4", "T-Var 10:b5"}));
    }

    // Functions

    TEST(Resolver, ModuleFunctionsSeeEachOther) {
        const Program program(
            "even(4);\n"
            "let even = func(n: u32) : bool { return odd(n); };\n"
            "let odd = func(n: u32) : bool { return even(n); };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("even", 0), "2:even");
        EXPECT_EQ(program.target("odd", 0), "3:odd");
        EXPECT_EQ(program.target("even", 2), "2:even");
    }

    TEST(Resolver, AFunctionCapturesNothing) {
        const std::string text =
            "let n : i32 = 0;\nlet g = func() { n += 1; };";
        EXPECT_EQ(errors(text), Errors{"C1 2:n"});

        const Program program(text);
        const auto&   diagnostic = program.diagnostics()[0];
        ASSERT_EQ(diagnostic.related.size(), 1);
        EXPECT_EQ(program.at(diagnostic.related[0].span), "1:n");

        EXPECT_EQ(errors("let f = func(a: i32) {\n"
                         "let g = func() { a; };\n};"),
                  Errors{"C1 2:a"});
    }

    TEST(Resolver, AHiddenVariableDoesNotHideAModuleFunction) {
        const Program program(
            "let f = func() { };\n"
            "let g = func() {\nlet f = 1;\nlet h = func() { f(); };\n};");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("f", 2), "1:f");
    }

    TEST(Resolver, ALocalFunctionCannotNameItself) {
        EXPECT_EQ(errors("let f = func() {\nlet g = func() { g(); };\n};"),
                  Errors{"T-Var 2:g"});
    }

    TEST(Resolver, ParameterNamesAreDistinct) {
        EXPECT_EQ(errors("let f = func(a: i32, b: i32) { a; b; };"), Errors{});
        EXPECT_EQ(errors("let f = func(a: i32,\na: i32) { };"),
                  Errors{"T-Func 2:a"});
    }

    TEST(Resolver, UnderscoreParametersHaveNoName) {
        EXPECT_EQ(errors("let f = func(_: i32, _: bool, a: i32) { a; };"),
                  Errors{});
        EXPECT_EQ(errors("let f = func(_: i32) {\n_; };"), Errors{"T-Var 2:_"});
    }

    TEST(Resolver, AParameterDoesNotHideATypeInItsSignature) {
        const Program program(
            "type t = i32;\nlet f = func(t: t, u: t) : t { return t; };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("t", 3), "1:t");
        EXPECT_EQ(program.target("t", 5), "2:t");
    }

    TEST(Resolver, SelfIsReportedOnce) {
        EXPECT_EQ(errors("self;"), Errors{"R8 1:self"});
        EXPECT_EQ(errors("let f = func(self: i32) { self; };"),
                  Errors{"R8 1:self"});
    }

    // Declarations

    TEST(Resolver, ModuleDeclarationsAreDistinct) {
        EXPECT_EQ(errors("let f = func() { };\nlet f = func() { };"),
                  Errors{"U3 2:f"});
        EXPECT_EQ(errors("type f = i32;\nlet f = func() { };"),
                  Errors{"U3 2:f"});
        EXPECT_EQ(errors("let const n = 1;\nlet const n = 2;"),
                  Errors{"U3 2:n"});
    }

    TEST(Resolver, AVariableOfMainCanHideAFunction) {
        const Program program(
            "let f = func() { };\nlet f = 1;\nf;\n"
            "let g = func() { f(); };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("f", 2), "2:f");
        EXPECT_EQ(program.target("f", 3), "1:f");
    }

    TEST(Resolver, TypesAreVisibleInTheirWholeBlock) {
        const Program program(
            "let a : list = 1;\n"
            "type list = struct { next: *list, n: node };\n"
            "type node = struct { l: *list };");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("list", 0), "2:list");
        EXPECT_EQ(program.target("node", 0), "3:node");

        EXPECT_EQ(errors("{ type t = i32; type t = u32; }"), Errors{"K7 1:t"});
        EXPECT_EQ(errors("type t = i32;\n{ type t = u32; let a : t = 1; }"),
                  Errors{});
        EXPECT_EQ(errors("{ type t = i32; }\nlet a : t = 1;"),
                  Errors{"WF-Named 2:t"});
    }

    TEST(Resolver, ANestedFunctionSeesTheTypesAroundIt) {
        EXPECT_EQ(errors("let f = func() {\ntype t = i32;\n"
                         "let g = func(a: t) { };\n};"),
                  Errors{});
    }

    TEST(Resolver, ADefaultValueSeesNoVariables) {
        EXPECT_EQ(errors("let const n = 1;\ntype t = struct { a: i32 = n };"),
                  Errors{});
        EXPECT_EQ(
            errors("{\nlet n = 1;\n{ type t = struct { a: i32 = n }; }\n}"),
            Errors{"T-TypeDecl 3:n"});
    }

    TEST(Resolver, TypesAndValuesAreNotInterchangeable) {
        EXPECT_EQ(errors("type t = i32;\nt;"), Errors{"T-Var 2:t"});
        EXPECT_EQ(errors("let a = i32;"), Errors{"T-Var 1:i32"});
        EXPECT_EQ(errors("let a = 1;\nlet b : a = 1;"), Errors{"WF-Named 2:a"});
        EXPECT_EQ(errors("let a = 1;\na::b;"), Errors{"WF-Named 2:a"});
    }

    TEST(Resolver, PreludeNames) {
        const Program program("let a : str = \"\";\nlet b : i32[2] = [1, 2];");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("str", 0), "<prelude>");
        EXPECT_EQ(program.target("i32", 0), "<prelude>");

        EXPECT_EQ(errors("type str = i32;"), Errors{"U10 1:str"});
        EXPECT_EQ(errors("let i32 = func() { };"), Errors{"U10 1:i32"});
    }

    TEST(Resolver, PubIsNotAllowedInMain) {
        EXPECT_EQ(errors("pub type t = i32;"), Errors{"U21 1:pub"});
        EXPECT_EQ(errors("{\npub type t = i32;\n}"), Errors{"U11 2:pub"});
        EXPECT_EQ(errors("let f = func() {\npub let a = 1;\n};"),
                  Errors{"U11 2:pub"});
    }

    // Constants

    TEST(Resolver, ConstantsAreVisibleInAnyOrder) {
        const Program program(
            "let f = func() : u32 { return n; };\n"
            "let const n = m * (2 + 1);\n"
            "let const m = 4;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("n", 0), "2:n");
        EXPECT_EQ(program.target("m", 0), "3:m");
    }

    TEST(Resolver, FormsOfConstants) {
        const std::string types =
            "type color = enum { Red };\n"
            "type shape = vari { Circle(u32), Dot };\n"
            "type point = struct { x: i32 };\n";
        const std::string use = "let f = func() { c; };\nlet const c = ";

        for (const auto* constant:
             {"-1", "!true", "'a'", "\"s\"", "[1, 2][0]", "color::Red",
              "shape::Circle(1)", "shape::Dot", "point { x: 1 }.x"}) {
            EXPECT_EQ(errors(types + use + constant + ";"), Errors{})
                << constant;
        }
        // These are variables, so the body does not see them.
        for (const auto* variable: {"f()", "v", "&>v", "1 + f()", "null"}) {
            EXPECT_EQ(errors("let v = 1;\n" + use + variable + ";"),
                      Errors{"T-Var 2:c"})
                << variable;
        }
    }

    TEST(Resolver, ConstantsThatDependOnEachOtherAreDeclared) {
        // Evaluating them will report the cycle.
        EXPECT_EQ(errors("let const a = b;\nlet const b = a;"), Errors{});
    }

    // Conditions and patterns

    TEST(Resolver, APatternBindsInItsBody) {
        const std::string type = "type s = vari { A(u32), B { x: u32 }, C };\n";

        const Program program(type +
                              "let v = s::C;\n"
                              "if v is s::A(n) => n; else => 0; endif;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("n", 1), "3:n");

        EXPECT_EQ(errors(type + "let v = s::C;\n"
                                "if v is s::A(n) => 1; else => n; endif;"),
                  Errors{"T-Var 3:n"});
        EXPECT_EQ(errors(type + "let v = s::C;\nif v\n"
                                "when is s::B { x } => x;\n"
                                "when is s::B { x: y } => y;\n"
                                "when is _ => 0;\nendif;"),
                  Errors{});
        EXPECT_EQ(errors("loop 1 is x => x; endloop;\nx;"),
                  Errors{"T-Var 2:x"});
    }

    TEST(Resolver, APatternBindsEachNameOnce) {
        EXPECT_EQ(errors("type s = vari { A(u32, u32) };\n"
                         "if 1 is s::A(n, n) => n; endif;"),
                  Errors{"P-Bind 2:n"});
        EXPECT_EQ(errors("if 1, 2\nwhen is a and is a => a;\nendif;"),
                  Errors{"C-And 2:a"});
    }

    TEST(Resolver, AndSeesTheBindingsOnItsLeft) {
        EXPECT_EQ(errors("if 1 when is a and a == 1 => a; endif;"), Errors{});
        EXPECT_EQ(errors("if 1 when a == 1 and is a => a; endif;"),
                  Errors{"T-Var 1:a"});
    }

    TEST(Resolver, OrBindsTheSameNamesOnBothSides) {
        const Program program("if 1\nwhen is a\nor is a\n=> a;\nendif;");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.target("a", 2), "2:a");

        EXPECT_EQ(errors("if 1\nwhen is a or is b => a + b;\nendif;"),
                  Errors{"K4 2:b"});
        EXPECT_EQ(errors("if 1\nwhen is a or == 1 => a;\nendif;"),
                  Errors{"K4 2:a"});
    }

    TEST(Resolver, FunctionConditions) {
        EXPECT_EQ(errors("let f = func(a: i32) : i32 { return a; };\n"
                         "if 1 when [] f == 1 => 1; when [2] f == 1 => 2; "
                         "endif;"),
                  Errors{});
        EXPECT_EQ(errors("if 1 when [a] f == b => 1; endif;"),
                  (Errors{"T-Var 1:a", "T-Var 1:f", "T-Var 1:b"}));
    }

    TEST(Resolver, CasesAreWrittenWithTheirType) {
        EXPECT_EQ(errors("if 1 is Red(n) => n; endif;"), Errors{"K15 1:Red"});
        // The cases of the prelude are never bindings.
        EXPECT_EQ(errors("if 1 is None => None; endif;"), Errors{});
        EXPECT_EQ(errors("let f = func(a: option<i32>) {"
                         "if a when is Some(n) => n; when is None => 0; endif;"
                         "};"),
                  Errors{});
    }

    // Later phases

    TEST(Resolver, UnsupportedCodeIsReportedOnce) {
        for (const auto* text:
             {"use std::io;\nio;", "trait T<A> { };",
              "let f = func<T : Add>(a: T) : T { a + a; };\nf(1);",
              "type t = struct<T : Copy> { a: T };\nt { a: 1 };"}) {
            const Program program(text);
            const auto    diagnostics = program.diagnostics();
            ASSERT_EQ(diagnostics.size(), 1) << text;
            EXPECT_EQ(diagnostics[0].code, DiagnosticCode::Unsupported) << text;
        }
    }
}  // namespace Z::Mana::Tests
