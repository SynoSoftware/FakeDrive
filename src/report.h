// What a drive received, judged from the files that it holds now.
#pragma once

#include "catalog.h"
#include "drive.h"

// Prints what `drive` received. True when every file is right, and no file is
// missing from a set of which some files came.
bool report(const Drive& drive, const Catalog& catalog);
