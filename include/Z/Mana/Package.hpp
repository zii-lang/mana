#pragma once

#include <Z/Mana/Check/TypedTree.hpp>
#include <Z/Mana/Collect/Resolution.hpp>
#include <Z/Mana/Ids.hpp>
#include <Z/Zaban/Langs/ZLang/ParsedFile.hpp>
#include <optional>
#include <string>
#include <vector>

namespace Z::Mana {
    using ParsedFile = Zaban::Langs::ZLang::ParsedFile;

    /// One directory of a package (U2). Holds its `.z` files and its `.zi`, if
    /// any.
    struct ModuleInput {
        /// {"web", "net"} for `web::net`.
        std::vector<std::string> path;
        std::vector<ParsedFile>  files;
    };

    struct Dependency {
        /// The first segment of its paths (U7).
        std::string name;
        PackageId   package;
    };

    /// Everything Mana needs to check one package. The driver builds it.
    struct PackageInput {
        std::string              name;
        std::vector<ModuleInput> modules;
        /// `main.z`, a module of its own (U21).
        std::optional<ParsedFile> main;
        std::vector<Dependency>   dependencies;
    };

    /// The result of checking a package.
    struct CheckedPackage {
        /// Kept because diagnostics and generic bodies refer to its files.
        PackageInput input;
        /// What the names in `main.z` refer to. Empty without a `main.z`.
        Collect::Resolution main_names;
        Check::TypedModule  main;
    };
}  // namespace Z::Mana
