#include <gtest/gtest.h>

#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }

        const std::string types =
            "type e = enum { A, B };"
            "type v = vari { U, P(i32, n: bool), F { a: i32, b: char } };"
            "type p = struct { x: i32, y: i32 = 2 };\n";
    }  // namespace

    // Declarations

    TEST(TypeDeclaration, NamesAreDistinct) {
        EXPECT_EQ(errors("type p = struct { a: i32,\na: bool };"),
                  Errors{"T-TypeDecl 2:a"});
        EXPECT_EQ(errors("type e = enum { A,\nA };"), Errors{"T-TypeDecl 2:A"});
        EXPECT_EQ(errors("type v = vari { A,\nA(i32) };"),
                  Errors{"T-TypeDecl 2:A"});
        EXPECT_EQ(errors("type v = vari { A { x: i32,\nx: i32 } };"),
                  Errors{"T-TypeDecl 2:x"});
        // Fields of different cases, and labels, are not related.
        EXPECT_EQ(errors("type v = vari { A { x: i32 }, B { x: i32 },"
                         "C(l: i32, l: i32) };"),
                  Errors{});
    }

    TEST(TypeDeclaration, Tags) {
        EXPECT_EQ(errors("type e = enum : i8 { A = -2, B, C, D, E = 127 };"),
                  Errors{});
        EXPECT_EQ(errors("type e = enum : i8 { A = -1, B,\nC = 0 };"),
                  Errors{"K12 2:C"});
        EXPECT_EQ(errors("type e = enum : u8 { A = 255,\nB, C };"),
                  Errors{"L2 2:B"});
        EXPECT_EQ(errors("type e = enum { A =\n-1 };"), Errors{"L6 2:-1"});
        EXPECT_EQ(errors("type e = enum : u8 { A =\n256 };"),
                  Errors{"L2 2:256"});
        EXPECT_EQ(errors("type e = enum { A =\n1 + 1 };"),
                  Errors{"K12 2:1 + 1"});
        EXPECT_EQ(errors("type e = enum { A =\n1.5 };"), Errors{"K12 2:1.5"});
        EXPECT_EQ(errors("type e = enum :\nbool { A, B = 7 };"),
                  Errors{"K12 2:bool"});
        EXPECT_EQ(errors("type t = i16; type e = enum : t { A = -1 };"),
                  Errors{});
        EXPECT_EQ(errors("type v = vari : u8 { A(i32) = 1,\nB = 1 };"),
                  Errors{"K12 2:B"});
    }

    TEST(TypeDeclaration, ATypeHasAFiniteSize) {
        EXPECT_EQ(errors("type l = struct {\nnext: l };"),
                  Errors{"WF-Size 2:next"});
        EXPECT_EQ(errors("type l = struct { next: *l, f: l -> l };"), Errors{});
        EXPECT_EQ(errors("type l = vari { Nil, Cons(i32,\nl[2]) };"),
                  Errors{"WF-Size 2:l[2]"});
        EXPECT_EQ(errors("type l = vari { Nil, Cons(i32, *l) };"), Errors{});
        // One report for one cycle, also when others use it.
        EXPECT_EQ(errors("type a = struct { b: b }; type b = struct {\na: a };"
                         "type c = struct { a: a, b: b };"),
                  Errors{"WF-Size 2:a"});
        EXPECT_EQ(errors("type t = struct { a: u, b: u }; type u = i32;"),
                  Errors{});
        EXPECT_EQ(errors("let f = func() { type l = struct {\nl: l }; };"),
                  Errors{"WF-Size 2:l"});
    }

    TEST(TypeDeclaration, AnOpaqueTypeIsUsedThroughAPointer) {
        EXPECT_EQ(errors("type n; type m = n;"
                         "type s = struct { a: *n, b: const *m, c: (*n)[2] };"
                         "let f = func(p: *n, q: const *n) : *m {"
                         "if p == null => return p; endif; p; };"
                         "let p : *n = null;"),
                  Errors{});
        const std::string n = "type n; type m = n;\n";
        EXPECT_EQ(errors(n + "let x : n;"), Errors{"WF-Opaque 2:n"});
        EXPECT_EQ(errors(n + "let x : m;"), Errors{"WF-Opaque 2:m"});
        EXPECT_EQ(errors(n + "let p : *n[2];"), Errors{"WF-Opaque 2:n"});
        EXPECT_EQ(errors(n + "type s = struct { a: n };"),
                  Errors{"WF-Opaque 2:n"});
        EXPECT_EQ(errors(n + "type v = vari { A(n), B { a: i32 } };"),
                  Errors{"WF-Opaque 2:n"});
        EXPECT_EQ(errors(n + "let f = func(a: n) { };"),
                  Errors{"WF-Opaque 2:n"});
        EXPECT_EQ(errors(n + "let f = func(p: *n) : n { *>p; };"),
                  (Errors{"WF-Opaque 2:n", "WF-Opaque 2:*>p"}));
        EXPECT_EQ(errors(n + "let f : n -> i32;"), Errors{"WF-Opaque 2:n"});
        // One report, also when the value is used again.
        EXPECT_EQ(errors(n + "let f = func(p: *n) { let x = *>p; let y = x; "
                             "};"),
                  Errors{"WF-Opaque 2:*>p"});
        // The type of the pointer is known only later.
        EXPECT_EQ(errors(n + "let f = func(p: *n) { let q = null; "
                             "let x = *>q; q = p; };"),
                  Errors{"WF-Opaque 2:*>q"});
    }

    TEST(TypeDeclaration, DefaultValues) {
        EXPECT_EQ(errors("type p = struct { a: i32 =\ntrue };"),
                  Errors{"T-TypeDecl 2:true"});
        // They see functions and constants.
        EXPECT_EQ(errors("type p = struct { a: i32 = f(), b: i32 = c };"
                         "let f = func() : i32 { p { }.a; };"
                         "let const c : i32 = 1;"),
                  Errors{});
        EXPECT_EQ(errors("let f = func() { type p = struct { a: i32 =\ng() }; "
                         "p { }; }; let g = func() { true; };"),
                  Errors{"T-TypeDecl 2:g()"});
        EXPECT_EQ(errors("{ type p = struct { a: i32 =\n'a' }; }"),
                  Errors{"T-TypeDecl 2:'a'"});
    }

    // Structs

    TEST(Struct, Literals) {
        EXPECT_EQ(Program(types + "let a = p { x: 1 };").type("a"), "p");
        EXPECT_EQ(errors(types + "p { y: 1, x: 2 };"), Errors{});
        EXPECT_EQ(errors(types + "p { y: 1 };"), Errors{"T-Struct 2:p"});
        EXPECT_EQ(errors(types + "p { x: 1, z: 2 };"), Errors{"T-Struct 2:z"});
        EXPECT_EQ(errors(types + "p { x: 1,\nx: 2 };"), Errors{"T-Struct 3:x"});
        EXPECT_EQ(errors(types + "p { x: true };"), Errors{"T-Struct 2:true"});
        EXPECT_EQ(errors(types + "e { x: 1 };"), Errors{"T-Struct 2:e"});
        EXPECT_EQ(errors("i32 { };"), Errors{"T-Struct 1:i32"});
        EXPECT_EQ(errors("type n; n { };"), Errors{"T-Struct 1:n"});
        EXPECT_EQ(errors(types + "type q = p; let a : p = q { x: 1 };"),
                  Errors{});
        EXPECT_EQ(errors(types + "p::<i32> { x: 1 };"),
                  Errors{"T-Turbofish 2:p::<i32>"});
        EXPECT_EQ(errors("str { len: 1 };"), Errors{"S9 1:str"});
    }

    TEST(Struct, Fields) {
        const auto program = types + "let a = p { x: 1 };";
        EXPECT_EQ(Program(program + "let b = a.x;").type("b"), "i32");
        EXPECT_EQ(Program(program + "let b = &>a.x;").type("b"), "*i32");
        EXPECT_EQ(errors(program + "a.x = 2; a.x += 1; a.x++;"), Errors{});
        EXPECT_EQ(errors(program + "\na.z;"), Errors{"T-Field 3:z"});
        EXPECT_EQ(errors("let a = 1;\na.x;"), Errors{"T-Field 2:x"});
        EXPECT_EQ(errors("\"a\".len;"), Errors{"S9 1:len"});
        // A value that is not a place can be read, and not written.
        EXPECT_EQ(errors(types + "p { x: 1 }.x;"), Errors{});
        EXPECT_EQ(errors(types + "p { x: 1 }.x = 1;"),
                  Errors{"T-Assign 2:p { x: 1 }.x"});
        EXPECT_EQ(errors("let f = func(a) {\na.x; };"), Errors{"T-Let 2:a"});
        EXPECT_EQ(errors("type s = struct { f: i32 -> i32 };"
                         "let f = func(s: s) : i32 { s.f(1); };"),
                  Errors{});
    }

    TEST(Struct, FieldsThroughAPointer) {
        const auto program =
            types + "let a = p { x: 1 }; let const c = p { x: 1 };";
        EXPECT_EQ(errors(program + "(&>a).x = 1;"), Errors{});
        EXPECT_EQ(errors(program + "\nc.x = 1;"), Errors{"M1 3:c.x"});
        EXPECT_EQ(errors(program + "\n(&>c).x = 1;"), Errors{"M2 3:(&>c).x"});
        // One level only (K8).
        EXPECT_EQ(errors(program + "let q = &>a;\n(&>q).x;"),
                  Errors{"T-Field 3:x"});
        // `const` is shallow (M7).
        EXPECT_EQ(errors("type s = struct { q: *i32 };"
                         "let f = func(s: const *s) { *>s.q = 1; };"),
                  Errors{});
        EXPECT_EQ(errors("type s = struct { a: i32[2] };"
                         "let f = func(s: const *s) {\ns.a[0] = 1; };"),
                  Errors{"M2 2:s.a[0]"});
    }

    // Enums and varis

    TEST(Enum, Members) {
        EXPECT_EQ(Program(types + "let a = e::A;").type("a"), "e");
        EXPECT_EQ(errors(types + "e::A == e::B;"), Errors{});
        EXPECT_EQ(errors(types + "e::A < e::B;"),
                  Errors{"T-Ord 2:e::A < e::B"});
        EXPECT_EQ(errors(types + "e::C;"), Errors{"T-Ctor 2:C"});
        EXPECT_EQ(errors(types + "let a : u32 = e::A;"),
                  Errors{"T-Let 2:e::A"});
        EXPECT_EQ(errors(types + "p::x;"), Errors{"T-Ctor 2:x"});
        EXPECT_EQ(errors(types + "type f = e; f::A == e::A;"), Errors{});
    }

    TEST(Variant, Cases) {
        EXPECT_EQ(Program(types + "let a = v::U;").type("a"), "v");
        EXPECT_EQ(Program(types + "let a = v::P;").type("a"),
                  "i32 -> bool -> v");
        EXPECT_EQ(Program(types + "let a = v::P(1);").type("a"), "bool -> v");
        EXPECT_EQ(Program(types + "let a = v::P(1, true);").type("a"), "v");
        EXPECT_EQ(Program(types + "let a = v::F { b: 'c', a: 1 };").type("a"),
                  "v");
        EXPECT_EQ(errors(types + "v::P('a');"), Errors{"T-App 2:'a'"});
        EXPECT_EQ(errors(types + "v::F;"), Errors{"K20 2:v::F"});
        EXPECT_EQ(errors(types + "v::U { };"), Errors{"K20 2:v::U"});
        EXPECT_EQ(errors(types + "v::P { n: true };"), Errors{"K20 2:v::P"});
        EXPECT_EQ(errors(types + "v::F { a: 1 };"), Errors{"T-VariLit 2:v::F"});
        EXPECT_EQ(errors(types + "v::F { a: 1, b: 'c', c: 1 };"),
                  Errors{"T-VariLit 2:c"});
        EXPECT_EQ(errors(types + "v::X { a: 1 };"), Errors{"T-VariLit 2:X"});
        EXPECT_EQ(errors(types + "v::U.a;"), Errors{"T-Field 2:a"});
        // K14
        EXPECT_EQ(errors(types + "v::U == v::U;"),
                  Errors{"T-Eq 2:v::U == v::U"});
    }

    TEST(Variant, AConstructorIsAFunction) {
        const auto program = types + "let const c = v::P;\n";
        EXPECT_EQ(errors(program + "let a : v = c(1, true);"), Errors{});
        // It is no constant (K28), so a function does not see it.
        EXPECT_EQ(errors(program + "let f = func() { c; };").size(), 1);
        EXPECT_EQ(errors(types + "v::U();").size(), 1);
    }

    TEST(DeclaredType, NoEmptyValue) {
        EXPECT_EQ(errors(types + "let a : p; let b : v; let c : e;"), Errors{});
        EXPECT_EQ(errors(types + "let a : e[2];"), Errors{"S5 2:a"});
    }

    TEST(DeclaredType, TraitsAreNotCheckedYet) {
        for (const auto* text: {"let a = 1; a.show();", "i64::from(1);",
                                "type e = enum { A }; e::from(1);"}) {
            const Program program(text);
            ASSERT_EQ(program.diagnostics().size(), 1) << text;
            EXPECT_EQ(program.diagnostics()[0].code,
                      DiagnosticCode::Unsupported)
                << text;
        }
    }
}  // namespace Z::Mana::Tests
