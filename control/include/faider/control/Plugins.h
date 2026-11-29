#pragma once

// The plugins Faider knows, kept between runs (as other audio programs keep theirs): a list of
// where each plugin is and what it is. Listing a plugin loads nothing; a plugin is only loaded when
// a section uses it.
//
//   - Loaded at start; any whose file has gone is left out.
//   - After a full scan of the standard folders, what was found is kept (and added), and what was
//     there before in those folders but wasn't found now is forgotten. Plugins added from elsewhere
//     (a file dropped in) stay while their file is there.
//   - Saved after every change.

#include "faider/hosts/Catalog.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace faider::control {

nlohmann::json pluginJson(const hosts::PluginInfo& info);
std::optional<hosts::PluginInfo> pluginFromJson(const nlohmann::json& j);
// Its file (or LV2 bundle folder) is there.
bool pluginPresent(const hosts::PluginInfo& info);

// Every plugin the catalog lists, as JSON.
nlohmann::json pluginsJson(const hosts::Catalog& catalog);
// Adds those listed whose files are there; returns how many were left out as gone.
size_t addPlugins(hosts::Catalog& catalog, const nlohmann::json& list);

// The list's file: written whole (to a temporary file, then moved over), read back.
bool savePlugins(const hosts::Catalog& catalog, const std::string& path, std::string& error);
// Returns how many listed were left out as gone (0 if there's no file yet).
size_t loadPlugins(hosts::Catalog& catalog, const std::string& path);

// After a full scan of `folders`: `found` is added; any plugin the catalog lists inside those
// folders that wasn't found, or any whose file has gone, is retired. Returns how many went.
size_t forgetMissing(hosts::Catalog& catalog, const std::vector<hosts::PluginInfo>& found, const std::vector<std::string>& folders);

}  // namespace faider::control
