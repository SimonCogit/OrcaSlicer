#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "libslic3r/CustomGCode.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"

#include "test_data.hpp"
#include "test_utils.hpp"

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

namespace {

// The target of the heater on each layer of a 20 mm cube with layers of 0.2 mm, for ranges of print_z.
std::vector<std::string> targets_by_layer(DynamicPrintConfig config, const std::vector<std::pair<double, double>> &ranges,
                                          std::vector<CustomGCode::Item> items = {}, std::string *out = nullptr)
{
    config.set_deserialize_strict({{"layer_height", "0.2"}, {"initial_layer_print_height", "0.2"}});
    for (const auto &[first, last] : ranges)
        items.push_back({first, CustomGCode::LocalHeater, 1, "", CustomGCode::local_heater_extra(last)});
    std::sort(items.begin(), items.end());
    Print print;
    Model model;
    init_print({TestMesh::cube_20x20x20}, print, model, config);
    model.plates_custom_gcodes[model.curr_plate_index] = {CustomGCode::SingleExtruder, items};
    print.apply(model, config);
    const std::string gcode = Slic3r::Test::gcode(print);
    if (out != nullptr)
        *out = gcode;

    std::istringstream       stream(gcode);
    std::vector<std::string> targets;
    std::string              target;
    for (std::string line; std::getline(stream, line);) {
        if (line.rfind("M42 P10 ", 0) == 0)
            target = line.substr(8);
        if (line.rfind(";LAYER_CHANGE", 0) == 0 || line.rfind("; CHANGE_LAYER", 0) == 0)
            targets.emplace_back();
        else if (!targets.empty() && line.rfind("G1 ", 0) == 0 && line.find(" E") != std::string::npos)
            targets.back() = target;
    }
    return targets;
}

} // namespace

TEST_CASE("Local heater is only on for the layers selected in the preview", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    config.set_deserialize_strict({{"local_heater_layers", "selected"}});
    // Layers 20 to 60, then 80 to 90, counted from 1.
    std::string                    gcode;
    const std::vector<std::string> targets = targets_by_layer(config, {{4.0, 12.0}, {16.0, 18.0}}, {}, &gcode);
    REQUIRE(targets.size() == 100);
    for (size_t layer = 1; layer <= targets.size(); ++layer) {
        CAPTURE(layer);
        REQUIRE(targets[layer - 1] == ((layer >= 20 && layer <= 60) || (layer >= 80 && layer <= 90) ? "S0.45" : "S0"));
    }
    // The end of the range is only information for the project.
    REQUIRE(gcode.find("LOCAL_HEATER_END") == std::string::npos);
}

TEST_CASE("Local heater uses one value for all the layers selected in the preview", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    // The value of the first layer is hidden: it has no effect, even above the limit of the printer.
    config.set_deserialize_strict({{"local_heater_layers", "selected"}, {"local_heater_power_initial_layer", "90"}, {"local_heater_max_power", "50"}});
    REQUIRE(validate(config).empty());
    const std::vector<std::string> targets = targets_by_layer(config, {{0.2, 2.0}});
    REQUIRE(targets.size() == 100);
    for (size_t layer = 1; layer <= targets.size(); ++layer) {
        CAPTURE(layer);
        REQUIRE(targets[layer - 1] == (layer <= 10 ? "S0.45" : "S0"));
    }
}

TEST_CASE("Local heater target is known to the preview", "[LocalHeater]")
{
    const auto [mode, expected, value] = GENERATE(table<const char *, LocalHeaterMode, float>(
        {{"off", lhmOff, 0.f}, {"power", lhmPower, 45.f}, {"temperature", lhmTemperature, 120.f}}));
    CAPTURE(mode);
    DynamicPrintConfig config = heater_config(mode);
    // The preview does not depend on the G-code of the printer.
    config.set_deserialize_strict({{"local_heater_gcode", "M999"}});
    Print print;
    init_and_process_print({TestMesh::cube_20x20x20}, print, config);
    GCodeProcessorResult result;
    ScopedTemporaryFile  file(".gcode");
    print.export_gcode(file.string(), &result, nullptr);

    REQUIRE(result.local_heater_mode == expected);
    size_t first_layer = 0, other_layers = 0;
    for (const auto &move : result.moves)
        if (move.type == EMoveType::Extrude && move.extrusion_role != erCustom) {
            const bool first = move.layer_id == 0;
            ++(first ? first_layer : other_layers);
            CAPTURE(move.layer_id);
            REQUIRE(move.local_heater == (first ? 0.f : value));
        }
    REQUIRE(first_layer > 0);
    REQUIRE(other_layers > 0);
}

TEST_CASE("Local heater stays off when no layer is selected in the preview", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    config.set_deserialize_strict({{"local_heater_layers", "selected"}});
    const std::vector<std::string> targets = targets_by_layer(config, {});
    REQUIRE(std::all_of(targets.begin(), targets.end(), [](const std::string &t) { return t == "S0"; }));
}

TEST_CASE("Local heater ignores the selected layers when it is used for the whole print", "[LocalHeater]")
{
    const std::vector<std::string> targets = targets_by_layer(heater_config("power"), {{4.0, 12.0}});
    REQUIRE(std::count(targets.begin(), targets.end(), "S0.45") == 99);
}

TEST_CASE("Local heater layers do not hide a pause inside their range", "[LocalHeater]")
{
    DynamicPrintConfig config = heater_config("power");
    config.set_deserialize_strict({{"local_heater_layers", "selected"}});
    std::string gcode;
    targets_by_layer(config, {{4.0, 12.0}}, {{8.0, CustomGCode::PausePrint, 1, "", ""}}, &gcode);
    REQUIRE(heater_lines(gcode) == std::vector<std::string>{"M98 P\"/macros/mode_puissance.g\"", "M42 P10 S0", "START_MARK",
        "M42 P10 S0.45", "M42 P10 S0", "PAUSE_MARK", "M42 P10 S0.45", "M42 P10 S0", "END_MARK"});
}

TEST_CASE("Local heater range survives another layer height and a damaged project", "[LocalHeater]")
{
    using namespace CustomGCode;
    const Info info{SingleExtruder, {{4.0, LocalHeater, 1, "", local_heater_extra(12.0)}}};
    REQUIRE(local_heater_end(info.gcodes.front()) == 12.0);
    // Layers of 0.3 mm: the first top at or above each limit.
    REQUIRE_FALSE(local_heater_on_layer(info, 3.6, 3.9));
    REQUIRE(local_heater_on_layer(info, 3.9, 4.2));
    REQUIRE(local_heater_on_layer(info, 11.7, 12.0));
    REQUIRE_FALSE(local_heater_on_layer(info, 12.0, 12.3));
    REQUIRE(local_heater_end({4.0, LocalHeater, 1, "", "unreadable"}) == 4.0);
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
