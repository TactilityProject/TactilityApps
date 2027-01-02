// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Net.h"
#include "Transport.h"

namespace ssh_app {

/**
 * Runs one session channel until it ends, connected to stdin, stdout and stderr.
 * @param command the command to run, or null for an interactive shell on a pty
 * @return the exit status of the remote side, or 255
 */
int runSession(Transport& transport, Net& net, const char* command, const char* host);

}
