#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/CustomGCode.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"

#include "test_data.hpp"

using namespace Slic3r;
using namespace Slic3r::Test;

namespace {

DynamicPrintConfig heater_config(const std::string &mode)
{
    // As PresetBundle does: full_print_config() leaves vectors of enums without their names, so they cannot be read from text.
    DynamicPrintConfig config;
    config.apply(FullPrintConfig::defaults());
    config.set_deserialize_strict({
        {"gcode_flavor", "reprapfirmware"},
        {"support_local_heater", "1"},
        {"local_heater_mode", mode},
        {"local_heater_power", "45"},
        {"local_heater_temperature", "120"},
        {"machine_start_gcode", "START_MARK"},
        {"machine_end_gcode", "END_MARK"},
        {"machine_pause_gcode", "PAUSE_MARK"},
    });
    return config;
}

// The lines of the default local heater G-code, the markers and the layer changes that carry one of them.
std::vector<std::string> heater_lines(const std::string &gcode)
{
    std::istringstream       stream(gcode);
    std::vector<std::string> lines;
    for (std::string line; std::getline(stream, line);)
        if (line.rfind("M98 ", 0) == 0 || line.rfind("M42", 0) == 0 || line.rfind("M568", 0) == 0 || line == "START_MARK" ||
            line == "END_MARK" || line == "PAUSE_MARK")
            lines.push_back(line);
    return lines;
}

std::vector<std::string> heater_lines(const DynamicPrintConfig &config) { return heater_lines(slice({TestMesh::cube_20x20x20}, config)); }

std::string validate(const DynamicPrintConfig &config)
{
    Print print;
    Model model;
    init_print({TestMesh::cube_20x20x20}, print, model, config);
    return print.validate().string;
}

} // namespace

TEST_CASE("Local heater in power mode starts after the first layer and is off before the end G-code", "[LocalHeater]")
{
    REQUIRE(heater_lines(heater_config("power")) == std::vector<std::string>{
        "M98 P\"/macros/mode_puissance.g\"", "M42 P10 S0", "START_MARK", "M42 P10 S0.45", "M42 P10 S0", "END_MARK"});
}

TEST_CASE("Local heater in temperature mode starts after the first layer and is off before the end G-code", "[LocalHeater]")
{
    REQUIRE(heater_lines(heater_config("temperature")) == std::vector<std::string>{
        "M98 P\"/macros/mode_temperature.g\"", "M568 P7 S0 A0", "START_MARK", "M568 P7 S120 A2", "M568 P7 S0 A0", "END_MARK"});
}

TEST_CASE("Local heater mode is saved by name", "[LocalHeater]")
{
    for (const char *mode : {"off", "power", "temperature"})
        REQUIRE(heater_config(mode).opt_serialize("local_heater_mode") == mode);
}

TEST_CASE("Local heater can be used on the first layer", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    config.set_deserialize_strict({{"local_heater_power_initial_layer", "20"}});
    const std::string gcode = slice({TestMesh::cube_20x20x20}, config);
    REQUIRE(heater_lines(gcode) == std::vector<std::string>{"M98 P\"/macros/mode_puissance.g\"", "M42 P10 S0", "START_MARK",
        "M42 P10 S0.2", "M42 P10 S0.45", "M42 P10 S0", "END_MARK"});
}

TEST_CASE("Local heater writes nothing when it is off or missing", "[LocalHeater]")
{
    const std::vector<std::string> markers{"START_MARK", "END_MARK"};
    SECTION("off in the filament") { REQUIRE(heater_lines(heater_config("off")) == markers); }
    SECTION("printer without a local heater")
    {
        DynamicPrintConfig config = heater_config("power");
        config.set_deserialize_strict({{"support_local_heater", "0"}});
        REQUIRE(heater_lines(config) == markers);
    }
}

TEST_CASE("Local heater is off during a pause inserted in the print", "[LocalHeater]")
{
    Print print;
    Model model;
    init_print({TestMesh::cube_20x20x20}, print, model, heater_config("power"));
    model.plates_custom_gcodes[model.curr_plate_index] = {CustomGCode::SingleExtruder, {{10.0, CustomGCode::PausePrint, 1, "", ""}}};
    print.apply(model, heater_config("power"));
    REQUIRE(heater_lines(gcode(print)) == std::vector<std::string>{"M98 P\"/macros/mode_puissance.g\"", "M42 P10 S0", "START_MARK",
        "M42 P10 S0.45", "M42 P10 S0", "PAUSE_MARK", "M42 P10 S0.45", "M42 P10 S0", "END_MARK"});
}

TEST_CASE("Local heater limits are checked before slicing", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    REQUIRE(validate(config).empty());
    SECTION("power")
    {
        config.set_deserialize_strict({{"local_heater_max_power", "40"}});
        REQUIRE(validate(config).find("power of the local heater") != std::string::npos);
    }
    SECTION("temperature")
    {
        config.set_deserialize_strict({{"local_heater_mode", "temperature"}, {"local_heater_temperature", "280"}});
        REQUIRE(validate(config).find("temperature of the local heater") != std::string::npos);
    }
    SECTION("empty G-code")
    {
        config.set_deserialize_strict({{"local_heater_gcode", ""}});
        REQUIRE(validate(config).find("empty") != std::string::npos);
    }
}

TEST_CASE("Local heater is off during a filament change and follows the filament", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    config.set_deserialize_strict({
        {"single_extruder_multi_material", "1"},
        {"filament_diameter", "1.75,1.75"},
        {"filament_colour", "#FF0000;#00FF00"},
        {"nozzle_temperature", "200,200"},
        {"nozzle_temperature_initial_layer", "200,200"},
        {"filament_map", "1,1"},
        {"flush_volumes_matrix", "0,100,100,0"},
        {"sparse_infill_filament", "2"},
        {"solid_infill_filament", "2"},
        {"change_filament_gcode", "CHANGE_MARK"},
        {"local_heater_mode", "power,power"},
        {"local_heater_power_initial_layer", "0,0"},
        {"local_heater_power", "45,30"},
    });
    const bool prime_tower = GENERATE(false, true);
    CAPTURE(prime_tower);
    config.set_deserialize_strict({{"enable_prime_tower", prime_tower ? "1" : "0"}});

    std::istringstream       stream(slice({TestMesh::cube_20x20x20}, config));
    std::string              target;
    std::vector<std::string> at_change;
    std::set<std::string>    after_change;
    bool                     changed = false;
    for (std::string line; std::getline(stream, line);) {
        if (line.rfind("M42 P10 ", 0) == 0) {
            target = line.substr(8);
            if (changed)
                after_change.insert(target);
            changed = false;
        } else if (line == "CHANGE_MARK") {
            at_change.push_back(target);
            changed = true;
        }
    }
    REQUIRE(at_change.size() > 10);
    REQUIRE(std::all_of(at_change.begin(), at_change.end(), [](const std::string &t) { return t == "S0"; }));
    REQUIRE(after_change.count("S0.3") == 1);
    REQUIRE(after_change.count("S0.45") == 1);
    REQUIRE(target == "S0");
}
