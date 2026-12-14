#pragma once

// A package from a folder of them (a workshop, a cache): <dir>/<mod>/<sha256>.cbpackage, its SHA-256
// checked against its name, then read by the package reader. What a server and a joining game do alike.

#include "package_format.h"

#include <memory>
#include <string>

namespace cb::package
{

std::string PackagePath( const std::string& dir, const std::string& mod, const std::string& sha256 );
// Null, and `why`, when it is not there, not the package its name says, or refused.
std::shared_ptr<const Package> LoadPackageFile( const std::string& dir, const std::string& mod, const std::string& sha256, std::string& why );

} // namespace cb::package
