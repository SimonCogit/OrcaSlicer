#include <catch2/catch_all.hpp>

#include <string>

#include <boost/filesystem.hpp>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Thread.hpp"
#include "libslic3r/Utils.hpp"

using namespace Slic3r;

TEST_CASE("AppConfig network version helpers", "[AppConfig]") {
    AppConfig config;

    SECTION("skipped versions starts empty") {
        auto skipped = config.get_skipped_network_versions();
        REQUIRE(skipped.empty());
    }

    SECTION("add and check skipped version") {
        config.add_skipped_network_version("02.01.01.52");
        REQUIRE(config.is_network_version_skipped("02.01.01.52"));
        REQUIRE_FALSE(config.is_network_version_skipped("02.03.00.62"));
    }

    SECTION("multiple skipped versions") {
        config.add_skipped_network_version("02.01.01.52");
        config.add_skipped_network_version("02.00.02.50");

        auto skipped = config.get_skipped_network_versions();
        REQUIRE(skipped.size() == 2);
        REQUIRE(config.is_network_version_skipped("02.01.01.52"));
        REQUIRE(config.is_network_version_skipped("02.00.02.50"));
    }

    SECTION("clear skipped versions") {
        config.add_skipped_network_version("02.01.01.52");
        config.clear_skipped_network_versions();
        REQUIRE_FALSE(config.is_network_version_skipped("02.01.01.52"));
    }

    SECTION("duplicate add is idempotent") {
        config.add_skipped_network_version("02.01.01.52");
        config.add_skipped_network_version("02.01.01.52");

        auto skipped = config.get_skipped_network_versions();
        REQUIRE(skipped.size() == 1);
        REQUIRE(config.is_network_version_skipped("02.01.01.52"));
    }
}

TEST_CASE("This build works offline by default", "[AppConfig]") {
    AppConfig config;
    // Stealth mode is forced until the setup wizard is finished.
    config.set("firstguide", "finish", true);
    REQUIRE(config.get_stealth_mode());
    REQUIRE_FALSE(config.get_bool("installed_networking"));
    REQUIRE_FALSE(config.has_cloud_provider("bbl"));

    SECTION("a configuration file") {
        // From an earlier version, or where the user has changed the settings since.
        const bool from_this_build = GENERATE(false, true);
        CAPTURE(from_this_build);
        const std::string             previous_dir = data_dir();
        const boost::filesystem::path dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca-conf-%%%%%%");
        boost::filesystem::create_directories(dir);
        set_data_dir(dir.string());

        config.set_bool("stealth_mode", false);
        config.set_bool("installed_networking", true);
        config.add_cloud_provider("bbl");
        if (!from_this_build)
            config.erase("app", "offline_defaults_applied");
        save_main_thread_id(); // save() is refused elsewhere
        config.save();
        AppConfig         loaded;
        const std::string error = loaded.load();

        set_data_dir(previous_dir);
        boost::filesystem::remove_all(dir);
        REQUIRE(error.empty());
        REQUIRE(loaded.get_stealth_mode() != from_this_build);
        REQUIRE(loaded.get_bool("installed_networking") == from_this_build);
        REQUIRE(loaded.has_cloud_provider("bbl") == from_this_build);
    }
}
