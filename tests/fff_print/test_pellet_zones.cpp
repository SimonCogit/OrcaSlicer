#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"

#include "test_helpers.hpp"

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
    std::istringstream       stream(slice({cube(20)}, config));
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
    REQUIRE(slice({cube(20)}, config).find("PRINT_START MIDDLE=215 TOP=180\n") != std::string::npos);
}

TEST_CASE("Pellet zones follow a filament change on a single extruder", "[PelletZones]")
{
    const bool prime_tower = GENERATE(false, true);
    CAPTURE(prime_tower);
    DynamicPrintConfig config = multifilament_config(2, {
        {"single_extruder_multi_material", "1"},
        {"enable_prime_tower", prime_tower ? "1" : "0"},
        {"wipe_tower_x", "20"},
        {"wipe_tower_y", "20"},
        {"sparse_infill_filament_id", "2"},
        {"pellet_modded_printer", "1"},
        {"pellet_heating_zones", "3"},
        {"pellet_zones_gcode", zones_gcode},
        {"pellet_middle_temperature_initial_layer", "215,245"},
        {"pellet_middle_temperature", "205,235"},
        {"pellet_top_temperature_initial_layer", "180,200"},
        {"pellet_top_temperature", "170,190"},
    });
    const std::vector<std::string> lines = zone_lines(config);
    // The zones are set once per change: never twice in a row to the same temperatures.
    REQUIRE(std::adjacent_find(lines.begin(), lines.end()) == lines.end());
    REQUIRE(std::count(lines.begin(), lines.end(), "PELLET M=205 T=170 W=0") > 1);
    REQUIRE(std::count(lines.begin(), lines.end(), "PELLET M=235 T=190 W=0") > 1);
    REQUIRE(lines.back() == "PELLET M=0 T=0 W=0");
}

// The G-code lines that set the tool temperatures on RepRapFirmware, without their comments.
static std::vector<std::string> rrf_lines(const DynamicPrintConfig &config)
{
    std::istringstream       stream(slice({cube(20)}, config));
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
    Print                print;
    GCodeProcessorResult result;
    init_and_process_print({cube(20)}, print, rrf_config());
    gcode(print, &result);
    for (const auto &move : result.moves)
        if (move.type == EMoveType::Extrude) {
            const int temperature = (int) std::lround(move.temperature);
            CAPTURE(temperature);
            REQUIRE((temperature == 220 || temperature == 230));
        }
}
