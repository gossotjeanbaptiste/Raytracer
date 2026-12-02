#pragma once

#include <ostream>

// Rendering without a window (image, animation frames, cluster worker).
bool isCliRequest(int argc, char **argv); // --output, --animate or --worker on the command line
int runCli(int argc, char **argv);
void printCliUsage(std::ostream &out);
