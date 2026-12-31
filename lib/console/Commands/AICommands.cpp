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

#include "AICommands.h"

#include <cstring>

#include "../../meatloaf/network/ai/ai_provider.h"
#include "../../include/debug.h"
#include "secrets.h"
#include "string_utils.h"

static const char *AI_USAGE =
    "Usage: ai\r\n"
    "       ai key <name> [key]\r\n"
    "       ai set <name> url|model|system <text>\r\n"
    "       ai default <name>\r\n"
    "A name can hold letters, digits, - and _.\r\n";

static int aiList()
{
    const std::string def = aiDefaultName(mlConfig.data());
    for (const std::string &name : aiProviderNames(mlConfig.data()))
    {
        AIProvider p;
        aiFindProvider(mlConfig.data(), name, p);
        std::string key;
        const std::string origin = aiOrigin(p.url);
        SecretRead read = origin.empty() ? SecretRead::Missing : secrets().get("ai", origin, key);
        Serial.printf("%c %s  %s  %s  %s\r\n", name == def ? '*' : ' ', name.c_str(),
                      p.url.empty() ? "(no url)" : p.url.c_str(), p.model.empty() ? "(no model)" : p.model.c_str(),
                      read == SecretRead::Ok ? "key set" : read == SecretRead::Missing ? "no key" : "key unreadable");
    }
    return EXIT_SUCCESS;
}

// The key itself is never printed, and no message repeats an argument of "ai key".
static int aiKey(const std::string &name, const char *key)
{
    if (key && !*key)
    {
        Serial.printf("The key is empty.\r\n");
        return EXIT_FAILURE;
    }
    AIProvider p;
    if (!aiFindProvider(mlConfig.data(), name, p) || aiOrigin(p.url).empty())
    {
        Serial.printf("No such provider, see \"ai\". Set its url first.\r\n");
        return EXIT_FAILURE;
    }
    const std::string origin = aiOrigin(p.url);
    if (!(key ? secrets().set("ai", origin, key) : secrets().remove("ai", origin)))
    {
        Serial.printf("Could not save the secrets file.\r\n");
        return EXIT_FAILURE;
    }
    Serial.printf("Key %s for %s\r\n", key ? "saved" : "removed", origin.c_str());
    if (key && origin.rfind("http://", 0) == 0)
        Serial.printf("Warning: the key will be sent unencrypted.\r\n");
    return EXIT_SUCCESS;
}

static int ai(int argc, char **argv)
{
    if (argc < 2)
        return aiList();

    const std::string verb = argv[1];
    std::string name = argc > 2 ? argv[2] : "";
    mstr::toLower(name);

    if (verb == "key" && (argc == 3 || argc == 4) && aiValidName(name))
        return aiKey(name, argc == 4 ? argv[3] : nullptr);

    if (verb == "set" && argc > 4 && aiValidName(name) &&
        (strcmp(argv[3], "url") == 0 || strcmp(argv[3], "model") == 0 || strcmp(argv[3], "system") == 0))
    {
        // The console drops arguments past 31, see console_settings.c.
        if (argc >= 31)
        {
            Serial.printf("Too many words, put the text in quotes.\r\n");
            return EXIT_FAILURE;
        }
        std::string text = argv[4];
        for (int i = 5; i < argc; i++)
            text += std::string(" ") + argv[i];
        if (!aiValidText(text))
        {
            Serial.printf("The text is not valid UTF-8, nothing changed.\r\n");
            return EXIT_FAILURE;
        }
        if (strcmp(argv[3], "url") == 0 && aiOrigin(text).empty())
        {
            Serial.printf("Not a usable url. Use http://host[:port]/path or https://...\r\n");
            return EXIT_FAILURE;
        }
        psram_json &providers = json_object_at(json_object_at(mlConfig.data(), "ai"), "providers");
        json_object_at(providers, name.c_str())[argv[3]] = text;
        mlConfig.save();
        return EXIT_SUCCESS;
    }

    if (verb == "default" && argc == 3 && aiValidName(name))
    {
        AIProvider p;
        if (!aiFindProvider(mlConfig.data(), name, p))
        {
            Serial.printf("No such provider, see \"ai\". Set its url first.\r\n");
            return EXIT_FAILURE;
        }
        json_object_at(mlConfig.data(), "ai")["default"] = name;
        mlConfig.save();
        return EXIT_SUCCESS;
    }

    Serial.printf(AI_USAGE);
    return EXIT_FAILURE;
}

namespace ESP32Console::Commands
{
    const ConsoleCommand getAICommand()
    {
        return ConsoleCommand("ai", &ai, "AI:// providers and keys", "[key|set|default]");
    }
}

#endif
