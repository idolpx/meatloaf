// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#pragma once

#include <string>
#include <vector>

#include "mlConfig.h"

// AI:// providers, from config.json: ai.default and ai.providers.<name>.url|model|system.
struct AIProvider { std::string name, url, model, system; };

std::string aiDefaultName(const psram_json &root); // "openai" when unset

// "" = the default. False when the provider has no url; out holds what there is.
bool aiFindProvider(const psram_json &root, const std::string &name, AIProvider &out);

std::vector<std::string> aiProviderNames(const psram_json &root); // openai always included
std::string aiOrigin(const std::string &url);      // "https://api.openai.com"; "" when not usable
std::string aiNameFromUrl(const std::string &url); // "AI://Ollama/" -> "ollama"
// Usable in ai://<name>. No dot: ai://x.d64 would be taken for a disk image.
bool aiValidName(const std::string &name);

// Text that mlConfig can save: it aborts on anything that is not UTF-8.
bool aiValidText(const std::string &text);

bool aiIsKeyLine(const std::string &line); // "ai key ...", quoted or not

// A command line with the key of "ai key <name> <key>" and any "sk-" word starred out.
std::string aiHideKey(const std::string &line);

#endif
