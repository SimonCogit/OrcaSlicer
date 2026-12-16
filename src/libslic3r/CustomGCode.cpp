#include "CustomGCode.hpp"
#include "Config.hpp"
#include "GCode.hpp"
#include "GCodeWriter.hpp"
#include "LocalesUtils.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace Slic3r {

namespace CustomGCode {

//BBS: useless config and function
#if 0
// If loaded configuration has a "colorprint_heights" option (if it was imported from older Slicer), 
// and if CustomGCode::Info.gcodes is empty (there is no color print data available in a new format
// then CustomGCode::Info.gcodes should be updated considering this option.
extern void update_custom_gcode_per_print_z_from_config(Info& info, DynamicPrintConfig* config)
{
	auto *colorprint_heights = config->option<ConfigOptionFloats>("colorprint_heights");
    if (colorprint_heights == nullptr)
        return;
    if (info.gcodes.empty() && ! colorprint_heights->values.empty()) {
		// Convert the old colorprint_heighs only if there is no equivalent data in a new format.
        const std::vector<std::string>& colors = ColorPrintColors::get();
        const auto& colorprint_values = colorprint_heights->values;
        info.gcodes.clear();
        info.gcodes.reserve(colorprint_values.size());
        int i = 0;
        for (auto val : colorprint_values)
            info.gcodes.emplace_back(Item{ val, ColorChange, 1, colors[(++i)%7] });

        info.mode = SingleExtruder;
	}

	// The "colorprint_heights" config value has been deprecated. At this point of time it has been converted
	// to a new format and therefore it shall be erased.
    config->erase("colorprint_heights");
}
#endif

// If information for custom Gcode per print Z was imported from older Slicer, mode will be undefined.
// So, we should set CustomGCode::Info.mode should be updated considering code values from items.
extern void check_mode_for_custom_gcode_per_print_z(Info& info)
{
    if (info.mode != Undef)
        return;

    bool is_single_extruder = true;
    for (auto item : info.gcodes) 
    {
        if (item.type == ToolChange) {
            info.mode = MultiAsSingle;
            return;
        }
        if (item.type == ColorChange && item.extruder > 1)
            is_single_extruder = false;
    }

    info.mode = is_single_extruder ? SingleExtruder : MultiExtruder;
}

static constexpr const char *LOCAL_HEATER_END = ";LOCAL_HEATER_END:";

std::string local_heater_extra(double end_print_z)
{
    return LOCAL_HEATER_END + float_to_string_decimal_point(end_print_z, 5);
}

double local_heater_end(const Item &item)
{
    const size_t prefix = std::string_view(LOCAL_HEATER_END).size();
    // An unreadable end leaves a range of one layer.
    return item.extra.rfind(LOCAL_HEATER_END, 0) == 0 ? std::max(item.print_z, string_to_double_decimal_point(item.extra.substr(prefix))) :
                                                        item.print_z;
}

bool local_heater_on_layer(const Info &info, double bottom_z, double print_z)
{
    // The preview reads the heights of the layers from the G-code, which has three decimals.
    // Static, because MSVC wants a local constexpr double to be captured by the lambda.
    static constexpr double tolerance = 0.002;
    return std::any_of(info.gcodes.begin(), info.gcodes.end(), [bottom_z, print_z](const Item &item) {
        return item.type == LocalHeater && print_z > item.print_z - tolerance && bottom_z < local_heater_end(item) - tolerance;
    });
}

// Return pairs of <print_z, 1-based extruder ID> sorted by increasing print_z from custom_gcode_per_print_z.
// print_z corresponds to the first layer printed with the new extruder.
std::vector<std::pair<double, unsigned int>> custom_tool_changes(const Info& custom_gcode_per_print_z, size_t num_extruders)
{
    std::vector<std::pair<double, unsigned int>> custom_tool_changes;
    for (const Item& custom_gcode : custom_gcode_per_print_z.gcodes)
        if (custom_gcode.type == ToolChange) {
            // If extruder count in PrinterSettings was changed, use default (0) extruder for extruders, more than num_extruders
            assert(custom_gcode.extruder >= 0);
            custom_tool_changes.emplace_back(custom_gcode.print_z, static_cast<unsigned int>(size_t(custom_gcode.extruder) > num_extruders ? 1 : custom_gcode.extruder));
        }
    return custom_tool_changes;
}

} // namespace CustomGCode

} // namespace Slic3r
