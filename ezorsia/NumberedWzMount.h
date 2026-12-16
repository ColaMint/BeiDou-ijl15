#pragma once

#include <windows.h>
#include <unknwn.h>
#include <cstddef>

namespace NumberedWzMount {
using CreateObjectFn = HRESULT(__cdecl*)(const wchar_t*, const GUID*, void**, IUnknown*);
// S_OK returns an AddRef'd original mount anchor; S_FALSE requests normal lookup.
using ResolveTargetFn = HRESULT(__cdecl*)(const wchar_t*, IUnknown**);

// Mounts Foo<number>.wz beside Foo.wz into the existing Foo namespace.
size_t Mount(IUnknown* root, CreateObjectFn createObject, const wchar_t* directory,
    ResolveTargetFn resolveTarget = nullptr);
void MountForClient();
}
