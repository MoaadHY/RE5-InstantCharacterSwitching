#include "logger.h"

#include <Windows.h>

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <share.h>
#include <string>

namespace CharSwitch::Log
{
    namespace
    {
        constexpr std::size_t kMaxLogBytes = 256u * 1024u; // Cap per-session log size at 256 KB.

        std::mutex g_mutex;
        std::FILE* g_file = nullptr;
        ULONGLONG g_startTickMs = 0;
        std::size_t g_bytesWritten = 0;
        bool g_limitReached = false;

        bool IsPathBoundary(unsigned char ch)
        {
            return ch < 0x20 || ch == '"' || ch == '\'' || ch == ')' || ch == ']' || ch == ',' || ch == ';';
        }

        // Defense-in-depth sanitizer: redacts Windows drive paths (e.g. X:\...) and UNC paths (\\host\share),
        // including paths containing spaces, so personal usernames or local folders never leak into logs.
        std::string SanitizeForPrivacy(std::string_view input)
        {
            std::string out;
            out.reserve(input.size());

            std::size_t i = 0;
            while (i < input.size())
            {
                const unsigned char ch = static_cast<unsigned char>(input[i]);

                // Match drive-letter paths like X:\... or X:/...
                if (i + 2 < input.size() && std::isalpha(ch) && input[i + 1] == ':' &&
                    (input[i + 2] == '\\' || input[i + 2] == '/'))
                {
                    out += "<redacted-path>";
                    i += 3;
                    while (i < input.size() && !IsPathBoundary(static_cast<unsigned char>(input[i])))
                    {
                        ++i;
                    }
                    continue;
                }

                // Match UNC paths like \\server\share...
                if (i + 2 < input.size() && input[i] == '\\' && input[i + 1] == '\\' &&
                    !IsPathBoundary(static_cast<unsigned char>(input[i + 2])) && input[i + 2] != ' ')
                {
                    out += "<redacted-path>";
                    i += 2;
                    while (i < input.size() && !IsPathBoundary(static_cast<unsigned char>(input[i])))
                    {
                        ++i;
                    }
                    continue;
                }

                out.push_back(input[i]);
                ++i;
            }
            return out;
        }

        std::string FormatElapsedPrefix()
        {
            const ULONGLONG elapsedMs = GetTickCount64() - g_startTickMs;
            const ULONGLONG totalSec = elapsedMs / 1000u;
            const ULONGLONG hours = totalSec / 3600u;
            const ULONGLONG mins = (totalSec / 60u) % 60u;
            const ULONGLONG secs = totalSec % 60u;
            const ULONGLONG ms = elapsedMs % 1000u;
            return std::format("[+{:02}:{:02}:{:02}.{:03}]", hours, mins, secs, ms);
        }

        void WriteRawUnlocked(std::string_view text)
        {
            if (!g_file)
            {
                return;
            }
            std::fwrite(text.data(), 1, text.size(), g_file);
            std::fflush(g_file);
            g_bytesWritten += text.size();
        }
    }

    void Init(const std::filesystem::path& logPath, bool enabled)
    {
        std::lock_guard lock(g_mutex);
        if (g_file)
        {
            std::fclose(g_file);
            g_file = nullptr;
        }
        g_startTickMs = GetTickCount64();
        g_bytesWritten = 0;
        g_limitReached = false;

        if (!enabled)
        {
            return;
        }

        g_file = _wfsopen(logPath.c_str(), L"w", _SH_DENYWR);
        if (g_file)
        {
            constexpr std::string_view kBanner =
                "# RE5 Character Switch v1.0.3 - Diagnostic Log\n"
                "# Privacy: Contains no usernames, Steam IDs, IP addresses, wall-clock timezone, or local file paths.\n"
                "# Safe to attach to bug reports. Press F6 in-game to capture a state snapshot.\n";
            WriteRawUnlocked(kBanner);
        }
    }

    void Shutdown()
    {
        std::lock_guard lock(g_mutex);
        if (g_file)
        {
            std::fclose(g_file);
            g_file = nullptr;
        }
    }

    void Write(std::string_view level, std::string_view message)
    {
        const std::string sanitized = SanitizeForPrivacy(message);
        const std::string line = std::format("{} [{}] {}\n", FormatElapsedPrefix(), level, sanitized);

        std::lock_guard lock(g_mutex);
        if (g_file && !g_limitReached)
        {
            if (g_bytesWritten + line.size() > kMaxLogBytes)
            {
                g_limitReached = true;
                const std::string capMsg = std::format(
                    "{} [WARN] Log size limit reached ({} KB); further entries suppressed for this session.\n",
                    FormatElapsedPrefix(), kMaxLogBytes / 1024u);
                WriteRawUnlocked(capMsg);
            }
            else
            {
                WriteRawUnlocked(line);
            }
        }
        if (IsDebuggerPresent())
        {
            OutputDebugStringA(line.c_str());
        }
    }
}
