# Mana

Mana is the semantic layer of the [Z programming language](https://github.com/zii-lang).
It takes the syntax trees that [Zaban](https://github.com/zii-lang/zaban)
produces for a package and decides whether the package is a valid Z program:
names, modules, types and ownership.

It is at an early stage. It checks the names and types of a single `main.z`:
functions, control flow, constants, structs, enums, varis and patterns.
Generics, other modules, traits and ownership are not checked yet. The plan and its phases are in the
[design page](https://zii-lang.github.io/design/docs/projects/mana/semantic_analysis).

## Building

You need CMake 3.25 or newer, Ninja, a compiler with C++26 support, and network
access when configuring. CMake downloads Zaban and Zirsakht, and GoogleTest if
it isn't installed.

```sh
make            # debug build, in build/debug
make test       # build and run the tests
make sanitize   # the tests with address and undefined behavior sanitizers
make format
```

## Using it

Link `mana::static`, build a `PackageInput` from parsed files, and pass it to a
`Z::Mana::Session`. Mana never opens files and never prints: the caller loads
and parses them, and reads `Session::diagnostics()`.

## License

[MIT](LICENSE)
