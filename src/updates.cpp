#include "updates.h"
#include "i18n.h"
#include "settings.h"
#include "signals.h"
#include "utils.h"

#include <algorithm>
#include <cstdio>

static std::string todayString() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[16];
    sprintf_s(buf, _countof(buf), "%04u-%02u-%02u", st.wYear, st.wMonth,
              st.wDay);
    return buf;
}

// "X.Y.Z" newer than the running build?
static bool isNewerVersion(const std::string& version) {
    int major = 0, minor = 0, patch = 0;
    if (sscanf_s(version.c_str(), "%d.%d.%d", &major, &minor, &patch) < 2) {
        return false;
    }
    if (major != TINTA_VERSION_MAJOR) return major > TINTA_VERSION_MAJOR;
    if (minor != TINTA_VERSION_MINOR) return minor > TINTA_VERSION_MINOR;
    return patch > TINTA_VERSION_PATCH;
}

static bool checkDue(const App& app) {
    return app.updateCheckEnabled && !app.updatesManagedByStore &&
           !app.updateCheckRunning && app.updateLastCheck != todayString();
}

void scheduleUpdateCheck(const App& app) {
    if (app.hwnd && checkDue(app)) SetTimer(app.hwnd, TIMER_UPDATE_CHECK, 10000, nullptr);
}

bool beginUpdateCheck(App& app) {
    // KillTimer cannot recall a queued WM_TIMER. Another window may also
    // have turned checks off during the ten-second startup delay.
    if (!checkDue(app) || !loadSettings().checkUpdates) return false;
    app.updateCheckRunning = true;
    return true;
}

void finishUpdateCheck(App& app, const std::string& version) {
    app.updateCheckRunning = false;
    // A failed or disabled check does not consume today's check.
    if (version.empty() || !app.updateCheckEnabled || app.updatesManagedByStore ||
        !loadSettings().checkUpdates) return;
    app.updateLastCheck = todayString();
    if (!isNewerVersion(version) || version == app.updateDismissedVersion) return;

    app.updateVersion = version;
    app.updateAvailable = true;
    wchar_t label[96];
    swprintf_s(label, _countof(label), tr(app, "update.available"), toWide(version).c_str());
    signalPush(app, SIG_INFO, SIGI_UPDATE, label, L"", L"v" + toWide(version),
               SIGA_OPEN_RELEASE, SIGC_DISMISS_UPDATE, false);
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void setUpdateChecks(App& app, bool enabled) {
    if (app.updatesManagedByStore) return;
    app.updateCheckEnabled = enabled;
    Settings settings = loadSettings();
    settings.checkUpdates = enabled;
    saveSettings(settings);

    if (enabled) {
        scheduleUpdateCheck(app);
    } else {
        if (app.hwnd) KillTimer(app.hwnd, TIMER_UPDATE_CHECK);
        // Update notices wait for an answer and never drain into the bell.
        // Removing the notice here does not dismiss a particular version.
        app.signalChips.erase(std::remove_if(app.signalChips.begin(), app.signalChips.end(),
            [](const App::SignalChip& c) { return c.action == SIGA_OPEN_RELEASE; }), app.signalChips.end());
        app.updateAvailable = false;
        app.updateVersion.clear();
    }
}
