#pragma once
#include <QString>

struct NativeBrowserResourceResult {
    bool changed=false;
    bool managed=false;
    QString note;
};

// Call only for Island's owned Firefox directory, while its enclosing profile
// lease is held and before Firefox starts. Custom/symlink files are untouched.
// The only managed preference is spare-process prelaunch; sandbox and site
// isolation preferences are deliberately outside this helper's scope.
NativeBrowserResourceResult configureOwnedFirefoxResources(const QString &profileDirectory,const QString &memoryMode);
