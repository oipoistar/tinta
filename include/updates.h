#ifndef TINTA_UPDATES_H
#define TINTA_UPDATES_H

#include "app.h"

// The window owns the timer and the result. Only the request runs off-thread.
void scheduleUpdateCheck(const App& app);
bool beginUpdateCheck(App& app);
void finishUpdateCheck(App& app, const std::string& version);
void setUpdateChecks(App& app, bool enabled);

#endif
