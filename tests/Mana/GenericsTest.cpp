#include <gtest/gtest.h>

#include <string>

#include "Program.hpp"

namespace Z::Mana::Tests {
    namespace {
        Errors errors(std::string text) {
            return Program(std::move(text)).errors();
        }

        const std::string types =
            "type box = struct<T> { a: T };"
            "type pair = struct<A, B = bool> { a: A, b: B };"
            "type tree = vari<T> { Leaf, Node(T, *tree<T>), F { x: T } };"
            "let id = func<T>(a: T) : T { return a; };\n";
    }  // namespace

    // Lists of type parameters

    TEST(TypeParameter, NamesAreDistinct) {
        EXPECT_EQ(errors("let f = func<T,\nT>(a: T) { };"),
                  Errors{"WF-Var 2:T"});
        EXPECT_EQ(errors("type s = struct<T,\nT> { a: T };"),
                  Errors{"WF-Var 2:T"});
        // One hides a type outside of it, like any other local type.
        EXPECT_EQ(Program("type t = i32; let f = func<t>(a: t) { a; };"
                          "let b = f('a');")
                      .type("b"),
                  "char");
    }

    TEST(TypeParameter, IsVisibleOnlyInItsDeclaration) {
        EXPECT_EQ(errors("let f = func<T>(a: T) { };\nlet b : T;"),
                  Errors{"WF-Named 2:T"});
        EXPECT_EQ(errors("type s = struct<T> { a: T };\ntype u = *T;"),
                  Errors{"WF-Named 2:T"});
        EXPECT_EQ(errors("let f = func<T>(a: T) {\nT; };"),
                  Errors{"T-Var 2:T"});
        EXPECT_EQ(errors("let f = func<T>(a:\nT<i32>) { };"),
                  Errors{"WF-Named 2:T<i32>"});
    }

    TEST(TypeParameter, Defaults) {
        EXPECT_EQ(Program(types + "let f = func(a: pair<i32>) { a.b; };"
                                  "let g = func(a: pair<i32, char>) { a.b; };")
                      .type("f"),
                  "pair<i32, bool> -> bool");
        EXPECT_EQ(errors("type s = struct<A = i32,\nB> { a: A, b: B };"),
                  Errors{"WF-Named 2:B"});
        // A default does not see the parameters.
        EXPECT_EQ(errors("type s = struct<A, B =\nA> { a: A, b: B };"),
                  Errors{"WF-Named 2:A"});
        EXPECT_EQ(errors("type s = struct<A = i32> { a: A }; let x : s;"),
                  Errors{});
        // It is checked also when nothing uses it.
        EXPECT_EQ(errors("type b = struct<T> { a: T };"
                         "type s = struct<A =\nb> { a: A };"),
                  Errors{"WF-Named 2:b"});
        EXPECT_EQ(errors("type s = struct<A =\ns> { a: *A };"),
                  Errors{"WF-Named 2:s"});
    }

    // Generic types

    TEST(GenericType, Arguments) {
        EXPECT_EQ(errors(types + "let a : box<i32>; let b : pair<i32, i32>;"
                                 "let c : *box<box<i32>>;"),
                  Errors{});
        EXPECT_EQ(errors(types + "let a : box;"), Errors{"WF-Named 2:box"});
        EXPECT_EQ(errors(types + "let a : box<i32, i32>;"),
                  Errors{"WF-Named 2:box<i32, i32>"});
        EXPECT_EQ(errors("let a : i32<i32>;"), Errors{"WF-Named 1:i32<i32>"});
        // An alias has no parameters.
        EXPECT_EQ(errors(types + "type b = box<i32>; let x : b;\n"
                                 "let y : b<i32>;"),
                  Errors{"WF-Named 3:b<i32>"});
        EXPECT_EQ(errors(types + "let a : box<missing>;"),
                  Errors{"WF-Named 2:missing"});
    }

    TEST(GenericType, Literals) {
        EXPECT_EQ(Program(types + "let a = box { a: 1 };").type("a"),
                  "box<u32>");
        EXPECT_EQ(Program(types + "let a = box::<i64> { a: 1 };").type("a"),
                  "box<i64>");
        EXPECT_EQ(
            Program(types + "let a = pair::<i64> { a: 1, b: true };").type("a"),
            "pair<i64, bool>");
        EXPECT_EQ(
            Program(types + "let a = box { a: box { a: 'c' } };").type("a"),
            "box<box<char>>");
        EXPECT_EQ(errors(types + "let a : box<i64> = box { a: 1 };"), Errors{});
        EXPECT_EQ(errors(types + "let a : box<i64> = box { a: true };"),
                  Errors{"T-Struct 2:true"});
        EXPECT_EQ(errors(types + "let a : i32 = box { a: true };"),
                  Errors{"T-Let 2:box { a: true }"});
        EXPECT_EQ(errors(types + "box::<i32, i32> { a: 1 };"),
                  Errors{"T-Turbofish 2:box::<i32, i32>"});
        // Two types with different arguments are different types.
        EXPECT_EQ(errors(types + "let a : box<i32>; let b : box<i64> =\na;"),
                  Errors{"T-Let 3:a"});
    }

    TEST(GenericType, Fields) {
        const auto program =
            types + "let a = pair { a: 'c', b: box { a: 1.5 } };";
        EXPECT_EQ(Program(program + "let b = a.a;").type("b"), "char");
        EXPECT_EQ(Program(program + "let b = a.b.a;").type("b"), "f64");
        EXPECT_EQ(Program(program + "let b = (&>a).b;").type("b"), "box<f64>");
        EXPECT_EQ(errors(program + "a.a = 'd';\na.a = 1;"),
                  Errors{"T-Assign 3:1"});
    }

    TEST(GenericType, Cases) {
        EXPECT_EQ(Program(types + "let a = tree::Node(1, null);").type("a"),
                  "tree<u32>");
        EXPECT_EQ(Program(types + "let a = tree::<i64>::Leaf;").type("a"),
                  "tree<i64>");
        EXPECT_EQ(Program(types + "let a = tree::<i64>::Node;").type("a"),
                  "i64 -> *tree<i64> -> tree<i64>");
        EXPECT_EQ(Program(types + "let a = tree::F { x: 'c' };").type("a"),
                  "tree<char>");
        EXPECT_EQ(errors(types + "let a = tree::Leaf;"),
                  Errors{"T-Inst 2:tree"});
        EXPECT_EQ(errors(types + "let a : tree<i32> = tree::Leaf;"), Errors{});
        // One mistake gives one report.
        EXPECT_EQ(errors(types + "tree::Missing;"), Errors{"T-Ctor 2:Missing"});
        EXPECT_EQ(errors(types + "tree::F;"), Errors{"K20 2:tree::F"});
        EXPECT_EQ(errors(types + "tree::F { };"),
                  Errors{"T-VariLit 2:tree::F"});
        EXPECT_EQ(errors(types + "tree::Leaf::<i32>;"),
                  Errors{"T-Turbofish 2:tree::Leaf::<i32>"});
    }

    TEST(GenericType, Patterns) {
        EXPECT_EQ(Program(types + "let f = func(t: tree<char>) {"
                                  "if t when is tree::Node(v, _) => v;"
                                  "when is tree::F { x } => x;"
                                  "when is tree::Leaf => 'c'; endif; };")
                      .type("f"),
                  "tree<char> -> char");
        // Through a pointer (P-Ptr).
        EXPECT_EQ(Program(types + "let f = func(t: const *tree<char>) {"
                                  "if t is tree::Node(v, _) => v; endif; };")
                      .type("v"),
                  "const *char");
        EXPECT_EQ(errors(types + "let f = func(t: tree<char>) {"
                                 "if t is tree::F { x:\n1 } => 1; endif; };"),
                  Errors{"P-Lit 3:1"});
        EXPECT_EQ(errors(types + "let f = func(t: box<char>) {"
                                 "if t is\ntree::Leaf => 1; endif; };"),
                  Errors{"P-Ctor 3:tree::Leaf"});
    }

    TEST(GenericType, HasAFiniteSize) {
        EXPECT_EQ(errors("type l = vari<T> { Nil, Cons(T,\nl<T>) };"),
                  Errors{"WF-Size 2:l<T>"});
        EXPECT_EQ(errors("type l = vari<T> { Nil, Cons(T, *l<T>) };"),
                  Errors{});
        // Through the argument of another type, if that stores it.
        EXPECT_EQ(errors(types + "type l = struct {\nn: box<l> };"),
                  Errors{"WF-Size 3:n"});
        EXPECT_EQ(errors(types + "type l = struct {\nn: box<box<l>[2]> };"),
                  Errors{"WF-Size 3:n"});
        EXPECT_EQ(errors(types + "type l = struct { n: box<*l> };"), Errors{});
        EXPECT_EQ(errors("type ref = struct<T> { p: *T };"
                         "type l = struct { n: ref<l>, m: ref<ref<l>> };"),
                  Errors{});
        // Used twice, but not in itself.
        EXPECT_EQ(errors(types + "type s = struct { a: box<box<i32>> };"),
                  Errors{});
        // Growing arguments end, too.
        EXPECT_EQ(errors("type g = struct<T> { a: *g<*T>, b: T };"
                         "type s = struct { a: g<i32> };"),
                  Errors{});
        EXPECT_EQ(errors("type g = struct<T> {\na: g<*T> };"),
                  Errors{"WF-Size 2:a"});
    }

    TEST(GenericType, DefaultValuesOfFields) {
        EXPECT_EQ(errors("type s = struct<T> { p: *T = null, n: i32 = 1 };"
                         "let a : s<i32> = s { };"),
                  Errors{});
        EXPECT_EQ(errors("type s = struct<T> { a: T =\n1 };"),
                  Errors{"T-TypeDecl 2:1"});
    }

    // Generic functions

    TEST(GenericFunction, IsUsedAtDifferentTypes) {
        const Program program(types +
                              "let a = id(1); let b = id('c');"
                              "let c = id::<i64>(1); let d = id(id);");
        EXPECT_EQ(program.type("id"), "T -> T");
        EXPECT_EQ(program.type("a"), "u32");
        EXPECT_EQ(program.type("b"), "char");
        EXPECT_EQ(program.type("c"), "i64");
        EXPECT_EQ(program.errors(), Errors{"T-Inst 2:id"});
        EXPECT_EQ(errors(types + "let f : i32 -> i32 = id; f(1);"), Errors{});
    }

    TEST(GenericFunction, RecordsTheTypeArguments) {
        const Program program(types + "let c = id::<i64>(1);");
        for (const auto& expression: program.tree().main.expressions) {
            const auto* name =
                std::get_if<Check::DeclarationReference>(&expression.node);
            if (name == nullptr) continue;
            ASSERT_EQ(name->type_arguments.size(), 1);
            EXPECT_EQ(program.describe(name->type_arguments[0]), "i64");
            return;
        }
        FAIL() << "the function is not in the tree";
    }

    TEST(GenericFunction, Turbofish) {
        EXPECT_EQ(errors(types + "id::<i32, i32>(1);"),
                  Errors{"T-Turbofish 2:id::<i32, i32>"});
        EXPECT_EQ(errors(types + "id::<bool>(1);"), Errors{"T-App 2:1"});
        EXPECT_EQ(errors("let f = func(a: i32) { }; f::<i32>(1);"),
                  Errors{"T-Turbofish 1:f::<i32>"});
        EXPECT_EQ(errors("let a = 1; a::<i32>;"),
                  Errors{"T-Turbofish 1:a::<i32>"});
        EXPECT_EQ(Program("let f = func<A, B = char>(a: A, b: B) { b; };"
                          "let x = f::<i32>(1, 'c');")
                      .type("x"),
                  "char");
        EXPECT_EQ(errors("let f = func<A, B>(a: A, b: B) { };"
                         "f::<i32>(1, 'c');"),
                  Errors{"T-Turbofish 1:f::<i32>"});
        // Nothing else can decide T.
        EXPECT_EQ(errors("let f = func<T>() { }; f::<i32>();\nf();"),
                  Errors{"T-Inst 2:f"});
    }

    TEST(GenericFunction, ArgumentsMustAgree) {
        const std::string first = "let f = func<T>(a: T, b: T) : T { a; };\n";
        EXPECT_EQ(errors(first + "f(1, 2); f('a', 'b');"), Errors{});
        EXPECT_EQ(errors(first + "f(1, 'b');"), Errors{"T-App 2:'b'"});
        EXPECT_EQ(errors(first + "let x : bool = f(1, 2);").size(), 2);
        EXPECT_EQ(Program(first + "let x = f(1);").errors(), Errors{});
    }

    TEST(GenericFunction, TheExpectedTypeReachesTheArguments) {
        // T-Const applies to the argument, because T is `const *i32`.
        const std::string p = types + "let n : i32 = 1; let p = &>n;";
        EXPECT_EQ(errors(p + "let b : box<const *i32> = box { a: p };"),
                  Errors{});
        EXPECT_EQ(errors(p + "let b : option<const *i32> = Some(p);"),
                  Errors{});
        EXPECT_EQ(errors(p + "let q : const *i32 = id(p);"), Errors{});
        EXPECT_EQ(errors(p + "let b = Some(p); let c : option<const *i32> =\n"
                             "b;"),
                  Errors{"T-Let 3:b"});
    }

    TEST(GenericFunction, TheBodyKnowsNothingAboutT) {
        EXPECT_EQ(errors("let f = func<T>(a: T) : *T {"
                         "let b = a; let c : T; c = b; let d = [c]; &>c; };"),
                  Errors{});
        EXPECT_EQ(errors("let f = func<T>(a: T, b: T) : T {\na + b; };"),
                  Errors{"T-Arith 2:a + b"});
        EXPECT_EQ(errors("let f = func<T>(a: T, b: T) : bool {\na == b; };"),
                  Errors{"T-Eq 2:a == b"});
        EXPECT_EQ(errors("let f = func<T>(a: T) : T {\n1; };"),
                  Errors{"T-Func 2:1"});
        EXPECT_EQ(errors("let f = func<A, B>(a: A) : B {\na; };"),
                  Errors{"T-Func 2:a"});
        EXPECT_EQ(errors("let f = func<T>() {\nlet a : T[2]; };"),
                  Errors{"S5 2:a"});
        // Pointers can always be compared.
        EXPECT_EQ(errors("let f = func<T>(a: *T, b: *T) { a == b; };"),
                  Errors{});
    }

    TEST(GenericFunction, NeedsAName) {
        EXPECT_EQ(errors("let f = func(g: i32 -> i32) { };"
                         "f(func<\nT>(a: T) : T { a; });"),
                  Errors{"T-LetGen 2:T"});
        EXPECT_EQ(errors("let _ = func<\nT>(a: T) { };"),
                  Errors{"T-LetGen 2:T"});
        EXPECT_EQ(errors("let f :\ni32 -> i32 = func<T>(a: T) : T { a; };"),
                  Errors{"T-LetGen 2:i32 -> i32"});
        // It is no place (P-Var).
        EXPECT_EQ(errors(types + "id = id::<i32>;"), Errors{"T-Assign 2:id"});
        EXPECT_EQ(errors(types + "&>id;"), Errors{"K17 2:id"});
    }

    TEST(GenericFunction, Local) {
        EXPECT_EQ(Program("let f = func() {"
                          "let g = func<T>(a: T) : T { a; };"
                          "let x = g(1); let y = g('c'); };")
                      .type("y"),
                  "char");
        // It sees the type parameters around it (T-Func), but no values.
        EXPECT_EQ(errors("let f = func<T>(a: T) : T {"
                         "let g = func<U>(b: T, c: U) : T { b; };"
                         "g(a, 1); };"),
                  Errors{});
        EXPECT_EQ(errors("let f = func<T>(a: T) {"
                         "let g = func<U>(c: U) {\na; }; };"),
                  Errors{"C1 2:a"});
        EXPECT_EQ(errors("{ let g = func<T>(a: T) { };\ng = g::<i32>; }"),
                  Errors{"T-Assign 2:g"});
    }

    TEST(GenericFunction, ALocalTypeKeepsTheTypeParameters) {
        const std::string wrap =
            "let wrap = func<T>(a: T) {"
            "type w = struct { v: T }; w { v: a }; };\n";
        EXPECT_EQ(Program(wrap + "let a = wrap('c').v;").type("a"), "char");
        // Without T in them, these two would be one type.
        EXPECT_EQ(errors(wrap + "let a = wrap(1); a =\nwrap('c');"),
                  Errors{"T-App 3:'c'"});
        EXPECT_EQ(Program("let f = func<T>(a: T) {"
                          "type w = struct<U> { v: T, u: U };"
                          "let x = w { v: a, u: 'c' }; let y : w<i32>; };")
                      .type("x"),
                  "w<T, char>");
    }

    // Functions that use each other (K7)

    TEST(GenericGroup, RecursionIsMonomorphic) {
        EXPECT_EQ(errors(types + "let size = func<T>(t: *tree<T>) : u32 {"
                                 "if t when is tree::Node(_, n) => "
                                 "size(*>n) + 1; else => 0; endif; };"
                                 "let a : tree<i32> = tree::Leaf;"
                                 "size(&>a);"),
                  Errors{});
        EXPECT_EQ(errors("let f = func<T>(a: T) {\nf(&>a); 1; };"),
                  Errors{"T-App 2:&>a"});
        EXPECT_EQ(errors("let f = func<T>(a: T) { f::<T>(a);\n"
                         "f::<i32>(1); };"),
                  Errors{"T-LetRec 2:f::<i32>"});
    }

    TEST(GenericGroup, OthersAreUsedAtAnyType) {
        const Program program(
            "let f = func<T>(n: u32, a: T) { if n > 0 => g(n, a); endif; };"
            "let g = func<U>(n: u32, b: U) { f(n, b); f(n, 1); f(n, 'c'); };"
            "g(1, true);");
        EXPECT_EQ(program.errors(), Errors{});
        EXPECT_EQ(program.type("g"), "u32 -> U -> unit");
    }

    TEST(GenericGroup, TypesThatAreFoundLater) {
        // The result of `g` is found after `f` used it, and contains T.
        for (const auto* text:
             {"let f = func<T>(n: u32, a: T) : T {"
              "if n == 0 => return g(n, a); endif; a; };"
              "let g = func<U>(n: u32, b: U) { f(n, b); f(n, 1); b; };",
              "let g = func<U>(n: u32, b: U) { f(n, b); f(n, 1); b; };"
              "let f = func<T>(n: u32, a: T) : T {"
              "if n == 0 => return g(n, a); endif; a; };"}) {
            const Program program(text);
            EXPECT_EQ(program.errors(), Errors{}) << text;
            EXPECT_EQ(program.type("g"), "u32 -> U -> U") << text;
        }
        EXPECT_EQ(errors("let g = func<U>(n: u32, b: U) { f(n, b); b; };"
                         "let f = func<T>(n: u32, a: T) : bool {"
                         "if n == 0 => return\ng(n, a); endif; true; };"),
                  Errors{"T-Inst 2:g"});
        EXPECT_EQ(errors("let f = func<T>(a: T) { g(a); };"
                         "let g = func<T>(a: T) { f(a); };")
                      .size(),
                  1);
    }

    TEST(GenericGroup, ATypeParameterStaysInItsFunction) {
        EXPECT_EQ(errors("let h = func(x) { f(1); };\n"
                         "let f = func<T>(t: T) { h(t); return; };"),
                  Errors{"WF-Var 1:h"});
        EXPECT_EQ(errors("let h = func(x: i32) { f(1); };"
                         "let f = func<T>(t: T) { h(1); return; };"),
                  Errors{});
    }

    // Opaque types as arguments

    TEST(OpaqueArgument, IsStoredBehindAPointer) {
        const std::string n =
            "type FILE; type handle = struct<T> { raw: *T };"
            "type deep = struct<T> { h: handle<T>, o: option<*T> };"
            "type bad = struct<T> { p: *option<T> };\n";
        EXPECT_EQ(errors(n + "let a : handle<FILE>; let b : deep<FILE>;"
                             "let c : option<*FILE>; type f = handle<FILE>;"),
                  Errors{});
        EXPECT_EQ(errors(n + "let a : option<FILE>;"),
                  Errors{"WF-Opaque 2:option<FILE>"});
        EXPECT_EQ(errors(n + "let a : *option<FILE>;"),
                  Errors{"WF-Opaque 2:option<FILE>"});
        EXPECT_EQ(errors(n + "let a : bad<FILE>;"),
                  Errors{"WF-Opaque 2:bad<FILE>"});
        EXPECT_EQ(errors(n + "type s = struct { a: *t<FILE> };"
                             "type t = struct<T> { f: T -> i32 };"),
                  Errors{"WF-Opaque 2:t<FILE>"});
        EXPECT_EQ(errors(n + "type s = struct<T> { p: *T, s: *s<T> };"
                             "let a : s<FILE>;"),
                  Errors{});
        // One report, also when a value has the type.
        EXPECT_EQ(errors(n + "let a : option<FILE> = None;"),
                  Errors{"WF-Opaque 2:option<FILE>"});
    }

    TEST(OpaqueArgument, InTypesThatUseEachOther) {
        // The answer for `b` is found while the one for `a` is open.
        const std::string n =
            "type FILE;"
            "type a = struct<T> { p: *b<T>, q: *c<T> };"
            "type b = struct<T> { p: *a<T> };"
            "type c = struct<T> { p: *b<T>, v: *option<T> };\n";
        for (const auto* name: {"a<FILE>", "b<FILE>", "c<FILE>"}) {
            EXPECT_EQ(errors(n + "let x : " + name + ";"),
                      Errors{"WF-Opaque 2:" + std::string(name)});
        }
        // Each type is looked at once, not once for each way to reach it.
        std::string deep = "type FILE; type t0 = struct<T> { p: *T };";
        for (int i = 60; i > 0; --i) {
            const auto inner = "t" + std::to_string(i - 1) + "<T>";
            deep += "type t" + std::to_string(i) +
                    " = struct<T> { a: " + inner + ", b: " + inner + " };";
        }
        EXPECT_EQ(errors(deep + "let x : t60<FILE>;"), Errors{});
    }

    TEST(OpaqueArgument, ThatIsInferred) {
        const std::string n =
            "type FILE; type handle = struct<T> { raw: *T };"
            "type both = struct<T> { raw: *T, v: option<T> };"
            "let id = func<T>(a: T) : T { a; };"
            "let ptr = func<T>(a: *T) : *T { a; };\n";
        EXPECT_EQ(errors(n + "let f = func(p: *FILE) { handle { raw: p }; "
                             "id(p); Some(p); };"),
                  Errors{});
        EXPECT_EQ(errors(n + "let f = func(p: *FILE) {"
                             "both { raw: p, v: None }; };"),
                  Errors{"WF-Opaque 2:None"});
        // A function is checked once, for every T that has a size.
        EXPECT_EQ(errors(n + "let f = func(p: *FILE) { ptr(p); };"),
                  Errors{"WF-Opaque 2:ptr"});
        EXPECT_EQ(errors(n + "ptr::<FILE>(null);"), Errors{"WF-Opaque 2:ptr"});
    }

    // Constants

    TEST(GenericConstant, Values) {
        EXPECT_EQ(errors(types + "let const c = box::<usize> { a: 3 };"
                                 "let a : i32[c.a];"
                                 "let f = func() { c; };"),
                  Errors{});
        EXPECT_EQ(errors("let const c : option<i32> = Some(1);"
                         "let const d : option<i32> = None;"
                         "let const e = option::<u8>::Some(1);"
                         "let f = func() { c; d; e; };"),
                  Errors{});
    }

    TEST(GenericConstant, AFunctionIsNoConstant) {
        EXPECT_EQ(errors("let f = func() : usize { 3; };\ntype t = i32[f()];"),
                  Errors{"K28 2:f"});
    }
}  // namespace Z::Mana::Tests
