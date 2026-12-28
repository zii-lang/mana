#include <gtest/gtest.h>

#include <Z/Mana/Session.hpp>

#include "Support.hpp"

namespace Z::Mana::Tests {
    TEST(Session, StartsEmpty) {
        const Session session;

        EXPECT_TRUE(session.diagnostics().empty());
    }

    TEST(Session, KeepsAPackageAfterItsSourceManagerIsGone) {
        Session   session;
        PackageId id{};
        {
            Zirsakht::Source::SourceManager sources;
            PackageInput                    input;
            input.name = "app";
            input.main = parse(sources, "let x = 1;");
            id         = session.check_package(std::move(input));
        }

        const auto& package = session.package(id);
        EXPECT_EQ(package.input.name, "app");
        ASSERT_TRUE(package.input.main.has_value());
        ASSERT_EQ(package.input.main->module.size(), 1);
        EXPECT_EQ(package.input.main->text->text(), "let x = 1;");
        EXPECT_TRUE(session.diagnostics().empty());
    }

    TEST(Session, PackageWithModulesAndADependency) {
        using Zaban::Langs::ZLang::FileKind;

        Zirsakht::Source::SourceManager sources;
        Session                         session;

        PackageInput library;
        library.name           = "web";
        const auto  library_id = session.check_package(std::move(library));
        const auto* before     = &session.package(library_id);

        ModuleInput module;
        module.path = {"app", "net"};
        module.files.push_back(
            parse(sources, "pub let port = func(a: i32) : i32 { return a; };"));
        module.files.push_back(parse(sources, "pub port : func(a: i32) : i32;",
                                     FileKind::Signature));

        PackageInput app;
        app.name = "app";
        app.modules.push_back(std::move(module));
        app.dependencies.push_back({"web", library_id});
        const auto app_id = session.check_package(std::move(app));

        EXPECT_NE(app_id, library_id);
        EXPECT_EQ(&session.package(library_id), before);
        const auto& input = session.package(app_id).input;
        ASSERT_EQ(input.modules.size(), 1);
        EXPECT_EQ(input.modules[0].files.size(), 2);
        ASSERT_EQ(input.dependencies.size(), 1);
        EXPECT_EQ(input.dependencies[0].package, library_id);
    }
}  // namespace Z::Mana::Tests
