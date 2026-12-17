#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <boost/filesystem.hpp>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"

#include "test_data.hpp"

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

const std::string zones_gcode = "PELLET M={pellet_middle_target} T={pellet_top_target} W={if pellet_zones_wait}1{else}0{endif}";

DynamicPrintConfig pellet_config()
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        {"pellet_modded_printer", "1"},
        {"pellet_heating_zones", "3"},
        {"pellet_zones_gcode", zones_gcode},
        {"pellet_middle_temperature_initial_layer", "215"},
        {"pellet_middle_temperature", "205"},
        {"pellet_top_temperature_initial_layer", "180"},
        {"pellet_top_temperature", "170"},
        {"machine_start_gcode", "START_MARK"},
        {"machine_end_gcode", "END_MARK"},
    });
    return config;
}

// The lines written by the zones G-code and the two markers, in order.
std::vector<std::string> zone_lines(const DynamicPrintConfig &config)
{
    std::istringstream       stream(slice({TestMesh::cube_20x20x20}, config));
    std::vector<std::string> lines;
    for (std::string line; std::getline(stream, line);)
        if (line.rfind("PELLET", 0) == 0 || line == "START_MARK" || line == "END_MARK")
            lines.push_back(line);
    return lines;
}

} // namespace

TEST_CASE("Pellet zones are heated before the start G-code, follow the layer change and are turned off", "[PelletZones]")
{
    REQUIRE(zone_lines(pellet_config()) == std::vector<std::string>{
        "PELLET M=215 T=180 W=1", "START_MARK", "PELLET M=205 T=170 W=0", "END_MARK", "PELLET M=0 T=0 W=0"});
}

TEST_CASE("Pellet zones are not set again when their temperature does not change", "[PelletZones]")
{
    DynamicPrintConfig config = pellet_config();
    config.set_deserialize_strict({{"pellet_middle_temperature", "215"}, {"pellet_top_temperature", "180"}});
    REQUIRE(zone_lines(config) == std::vector<std::string>{
        "PELLET M=215 T=180 W=1", "START_MARK", "END_MARK", "PELLET M=0 T=0 W=0"});
}

TEST_CASE("Two pellet zones leave the middle zone off", "[PelletZones]")
{
    DynamicPrintConfig config = pellet_config();
    config.set_deserialize_strict({{"pellet_heating_zones", "2"}});
    REQUIRE(zone_lines(config) == std::vector<std::string>{
        "PELLET M=0 T=180 W=1", "START_MARK", "PELLET M=0 T=170 W=0", "END_MARK", "PELLET M=0 T=0 W=0"});
}

TEST_CASE("Pellet zones write nothing for one zone or a filament printer", "[PelletZones]")
{
    const std::vector<std::string> markers{"START_MARK", "END_MARK"};
    DynamicPrintConfig config = pellet_config();
    SECTION("one zone") { config.set_deserialize_strict({{"pellet_heating_zones", "1"}}); }
    SECTION("filament printer") { config.set_deserialize_strict({{"pellet_modded_printer", "0"}}); }
    REQUIRE(zone_lines(config) == markers);
}

TEST_CASE("Zone temperatures are available in the start G-code", "[PelletZones]")
{
    DynamicPrintConfig config = pellet_config();
    config.set_deserialize_strict({{"machine_start_gcode",
        "PRINT_START MIDDLE=[pellet_middle_temperature_initial_layer] TOP={pellet_top_temperature_initial_layer[0]}"}});
    REQUIRE(slice({TestMesh::cube_20x20x20}, config).find("PRINT_START MIDDLE=215 TOP=180\n") != std::string::npos);
}

// The G-code lines that set the tool temperatures on RepRapFirmware, without their comments.
static std::vector<std::string> rrf_lines(const DynamicPrintConfig &config)
{
    std::istringstream       stream(slice({TestMesh::cube_20x20x20}, config));
    std::vector<std::string> lines;
    for (std::string line; std::getline(stream, line);)
        if (line.rfind("G10 ", 0) == 0 || line.rfind("M104", 0) == 0 || line.rfind("M109", 0) == 0 || line.rfind("M116", 0) == 0 ||
            line == "START_MARK" || line == "END_MARK")
            lines.push_back(line.substr(0, line.find(" ;")));
    return lines;
}

static DynamicPrintConfig rrf_config()
{
    DynamicPrintConfig config = pellet_config();
    config.set_deserialize_strict({
        {"gcode_flavor", "reprapfirmware"},
        {"pellet_zones_gcode", ""},
        {"nozzle_temperature_initial_layer", "230"},
        {"nozzle_temperature", "220"},
    });
    return config;
}

TEST_CASE("RepRapFirmware gets the temperatures of all pellet zones in one command", "[PelletZones]")
{
    DynamicPrintConfig config = rrf_config();
    SECTION("every zone changes after the first layer")
    {
        const std::vector<std::string> lines = rrf_lines(config);
        REQUIRE(lines.front() == "G10 P0 S180:215:230");
        REQUIRE(lines.back() == "END_MARK");
        REQUIRE(std::count(lines.begin(), lines.end(), "G10 P0 S170:205:220") == 1);
    }
    SECTION("only the nozzle changes")
    {
        config.set_deserialize_strict({{"pellet_middle_temperature", "215"}, {"pellet_top_temperature", "180"}});
        const std::vector<std::string> lines = rrf_lines(config);
        REQUIRE(std::count(lines.begin(), lines.end(), "G10 P0 S180:215:220") == 1);
    }
    SECTION("only the top zone changes")
    {
        config.set_deserialize_strict({{"pellet_middle_temperature", "215"}, {"nozzle_temperature", "230"}});
        const std::vector<std::string> lines = rrf_lines(config);
        REQUIRE(std::count(lines.begin(), lines.end(), "G10 P0 S170:215:230") == 1);
    }
    SECTION("zones that stay off")
    {
        config.set_deserialize_strict({{"pellet_middle_temperature", "0"}, {"pellet_top_temperature", "0"},
            {"pellet_middle_temperature_initial_layer", "0"}, {"pellet_top_temperature_initial_layer", "0"}});
        REQUIRE(rrf_lines(config).front() == "G10 P0 S0:0:230");
    }
    SECTION("two zones")
    {
        config.set_deserialize_strict({{"pellet_heating_zones", "2"}});
        REQUIRE(rrf_lines(config).front() == "G10 P0 S180:230");
    }
    // A single value would give all heaters of the tool the nozzle temperature.
    for (const std::string &line : rrf_lines(config))
        if (line.rfind("G10 ", 0) == 0) {
            CAPTURE(line);
            REQUIRE(line.find(':') != std::string::npos);
        }
}

TEST_CASE("RepRapFirmware zones are restored after a start G-code that uses M109", "[PelletZones]")
{
    DynamicPrintConfig config = rrf_config();
    config.set_deserialize_strict({{"machine_start_gcode", "M109 S230"}});
    const std::vector<std::string> lines = rrf_lines(config);
    REQUIRE(lines.size() > 1);
    REQUIRE(lines[0] == "M109 S230");
    REQUIRE(lines[1] == "G10 P0 S180:215:230");
}

TEST_CASE("RepRapFirmware keeps one nozzle temperature without pellet zones", "[PelletZones]")
{
    DynamicPrintConfig config = rrf_config();
    config.set_deserialize_strict({{"pellet_heating_zones", "1"}});
    REQUIRE(rrf_lines(config).front() == "G10 S230");
}

TEST_CASE("The preview reads the nozzle temperature of a RepRapFirmware pellet tool", "[PelletZones]")
{
    // The same path as the application: the export fills the result that the preview draws.
    Print                         print;
    GCodeProcessorResult          result;
    const boost::filesystem::path path = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("pellet-%%%%%%.gcode");
    init_and_process_print({TestMesh::cube_20x20x20}, print, rrf_config());
    print.export_gcode(path.string(), &result, nullptr);
    boost::filesystem::remove(path);

    size_t extrusions = 0;
    for (const auto &move : result.moves)
        if (move.type == EMoveType::Extrude) {
            ++extrusions;
            const int temperature = (int) std::lround(move.temperature);
            CAPTURE(temperature);
            REQUIRE((temperature == 220 || temperature == 230));
        }
    REQUIRE(extrusions > 0);
}

TEST_CASE("Slicing is refused while a pellet zone in use has no temperature", "[PelletZones]")
{
    DynamicPrintConfig config = rrf_config();
    std::string        expected;
    SECTION("all zones set") {}
    SECTION("top zone, first layer")
    {
        config.set_deserialize_strict({{"pellet_top_temperature_initial_layer", "0"}});
        expected = "top zone";
    }
    SECTION("middle zone, other layers")
    {
        config.set_deserialize_strict({{"pellet_middle_temperature", "0"}});
        expected = "middle zone";
    }
    SECTION("the middle zone is not in use")
    {
        config.set_deserialize_strict({{"pellet_heating_zones", "2"}, {"pellet_middle_temperature", "0"}});
    }
    SECTION("filament printer")
    {
        config.set_deserialize_strict({{"pellet_modded_printer", "0"}, {"pellet_top_temperature", "0"}});
    }
    Print print;
    Model model;
    init_print({TestMesh::cube_20x20x20}, print, model, config);
    StringObjectException warning;
    const std::string     error = print.validate(&warning).string;
    CAPTURE(error);
    REQUIRE(error.empty() == expected.empty());
    REQUIRE(error.find(expected) != std::string::npos);
    REQUIRE(warning.string.find("one heating zone") == std::string::npos);
}

TEST_CASE("A RepRapFirmware pellet printer with one heating zone gives a warning", "[PelletZones]")
{
    DynamicPrintConfig config = rrf_config();
    config.set_deserialize_strict({{"pellet_heating_zones", "1"}});
    Print print;
    Model model;
    init_print({TestMesh::cube_20x20x20}, print, model, config);
    StringObjectException warning;
    REQUIRE(print.validate(&warning).string.empty());
    REQUIRE(warning.string.find("one heating zone") != std::string::npos);
}

TEST_CASE("Pellet temperatures are compared with the recommended range", "[PelletZones]")
{
    using Zone = Print::PelletZone;
    DynamicPrintConfig config = rrf_config();
    config.set_deserialize_strict({
        {"pellet_top_temperature_initial_layer", "180"}, {"pellet_top_temperature", "180"},
        {"pellet_middle_temperature_initial_layer", "200"}, {"pellet_middle_temperature", "200"},
        {"nozzle_temperature_initial_layer", "230"}, {"nozzle_temperature", "220"},
        {"nozzle_temperature_range_low", "175"}, {"nozzle_temperature_range_high", "240"},
    });
    std::vector<std::pair<Zone, int>> expected;
    SECTION("in the range") {}
    SECTION("nozzle too hot on the first layer")
    {
        config.set_deserialize_strict({{"nozzle_temperature_initial_layer", "250"}});
        expected = {{Zone::Nozzle, 250}};
    }
    SECTION("nozzle too cold")
    {
        config.set_deserialize_strict({{"nozzle_temperature", "170"}});
        expected = {{Zone::Nozzle, 170}};
    }
    SECTION("upper zones too cold")
    {
        config.set_deserialize_strict({{"pellet_top_temperature_initial_layer", "160"}, {"pellet_middle_temperature", "174"}});
        expected = {{Zone::Top, 160}, {Zone::Middle, 174}};
    }
    SECTION("upper zones too hot")
    {
        config.set_deserialize_strict({{"pellet_top_temperature", "241"}, {"pellet_middle_temperature", "242"}});
        expected = {{Zone::Top, 241}, {Zone::Middle, 242}};
    }
    SECTION("the middle zone is not in use")
    {
        config.set_deserialize_strict({{"pellet_heating_zones", "2"}, {"pellet_middle_temperature", "300"}});
    }
    SECTION("no range")
    {
        config.set_deserialize_strict({{"nozzle_temperature_range_low", "0"}, {"nozzle_temperature_range_high", "0"}, {"nozzle_temperature", "400"}});
    }
    SECTION("filament printer")
    {
        config.set_deserialize_strict({{"pellet_modded_printer", "0"}, {"nozzle_temperature", "400"}});
    }
    Print print;
    Model model;
    init_print({TestMesh::cube_20x20x20}, print, model, config);
    std::vector<std::pair<Zone, int>> found;
    for (const Print::TemperatureIssue &issue : print.temperatures_out_of_recommended_range())
        found.emplace_back(issue.zone, issue.temperature);
    REQUIRE(found == expected);
}
