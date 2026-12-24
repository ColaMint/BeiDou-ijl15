#include "stdafx.h"
#include "EquipEffectHook.h"
#include "Logger.h"
#include "wvs/avatar.h"
#include "wvs/util.h"
#include <map>
#include <string>

namespace {
constexpr uintptr_t kUpdate = 0x004522A6;
constexpr uintptr_t kDestructor = 0x0045011C;
constexpr int kCapeSlot = 9;
constexpr int kActionCount = 162;
constexpr DWORD kRetryMs = 5000;
constexpr int kMaxFrames = 512;

// Only inspect IDs whose effects were migrated. Ordinary capes in the same
// numeric range keep their native rendering without repeated missing lookups.
bool HasMigratedEffect(int id) {
    static const int ids[] = {
#include "equip_effect_ids.inc"
    };
    return std::binary_search(ids, ids + sizeof(ids) / sizeof(ids[0]), id);
}

using UpdateFn = void(__thiscall*)(CAvatar*);
using DestructorFn = void*(__thiscall*)(CAvatar*);
using ActionNameFn = Ztl_bstr_t*(__cdecl*)(Ztl_bstr_t*, int);
UpdateFn g_update = reinterpret_cast<UpdateFn>(kUpdate);
DestructorFn g_destructor = reinterpret_cast<DestructorFn>(kDestructor);
bool g_installed = false;
thread_local bool g_inUpdate = false;

struct AvatarEffect {
    int itemId = 0;
    int action = -1;
    int ridingId = -1;
    DWORD nextRetry = 0;
    bool retryPending = false;
    bool reportedError = false;
    IWzPropertyPtr effect;
    IWzGr2DLayerPtr layer;
    IWzVector2DPtr anchor;
    IWzGr2DLayerPtr overlay;
    std::wstring selected;
    int position = 0;
    int fixed = 0;
    int z = -2;
    int flip = -1;
    int visible = -1;
    int alpha = -1;
    UINT color = 0;
};

// Own COM references outside the native object; never repurpose m_bBlinking or
// change CAvatar's layout. The native destructor hook releases these first.
std::map<CAvatar*, AvatarEffect> g_effects;

Ztl_variant_t LayerInteger(int value) {
    // Ztl_variant_t(int) emits VT_INT (22). Gr2D_DX8::InsertCanvas checks
    // for VT_I4 (3) exactly; any other type makes the delay -1, meaning an
    // indefinitely held frame. This also applies to alpha/zoom parameters.
    return Ztl_variant_t(static_cast<long>(value), VT_I4);
}

IWzPropertyPtr Property(IWzProperty* parent, const wchar_t* path) {
    if (!parent) return nullptr;
    Ztl_variant_t value = parent->item[path];
    IUnknown* unknown = value.GetUnknown();
    IWzPropertyPtr result;
    if (unknown) {
        const HRESULT hr = unknown->QueryInterface(
            __uuidof(IWzProperty), reinterpret_cast<void**>(&result));
        if (hr != E_NOINTERFACE) _com_util::CheckError(hr);
    }
    return result;
}

int Integer(IWzProperty* parent, const wchar_t* key, int fallback) {
    return parent ? get_int32(parent->item[key], fallback) : fallback;
}

IWzPropertyPtr TryObject(const wchar_t* path) {
    try {
        Ztl_variant_t value = get_rm()->GetObjectA(path);
        IWzPropertyPtr result;
        IUnknown* unknown = value.GetUnknown();
        if (unknown) {
            const HRESULT hr = unknown->QueryInterface(
                __uuidof(IWzProperty), reinterpret_cast<void**>(&result));
            if (hr != E_NOINTERFACE) _com_util::CheckError(hr);
        }
        return result;
    } catch (const _com_error&) {
        // ResMan reports absent paths as HRESULTs on some resource DLL builds.
        return nullptr;
    }
}

void LoadEffect(AvatarEffect& state) {
    const wchar_t* banks[] = {L"Effect/EquipEff.img", L"Effect/ItemEff.img"};
    for (const auto bank : banks) {
        wchar_t path[128];
        swprintf_s(path, L"%s/%d/effect", bank, state.itemId);
        state.effect = TryObject(path);
        if (state.effect) {
            state.reportedError = false;
            return;
        }
    }
    if (!state.reportedError) {
        Logger::WriteFormat("[EquipEff] item=%d missing modern /effect resource; retry=5s\r\n",
                            state.itemId);
        state.reportedError = true;
    }
}

std::wstring ActionName(int action) {
    if (action < 0 || action >= kActionCount) return L"";
    Ztl_bstr_t name;
    reinterpret_cast<ActionNameFn>(0x004A8CE6)(&name, action);
    const wchar_t* text = name;
    return text ? text : L"";
}

IWzPropertyPtr SelectSequence(AvatarEffect& state, const std::wstring& action,
                             std::wstring& selected) {
    IWzPropertyPtr sequence = Property(state.effect, action.c_str());
    selected = action;
    // CMS 230 uses backDefault as a back-facing variant, not an always-on layer.
    // The CMS 230 metadata aliases ladder/rope to its frames. This fallback
    // also permits the unexpanded modern source tree to be previewed.
    if (!sequence && (action == L"ladder" || action == L"rope" ||
                      action == L"ladder2" || action == L"rope2")) {
        selected = L"backDefault";
        sequence = Property(state.effect, selected.c_str());
    }
    if (!sequence) {
        selected = L"default";
        sequence = Property(state.effect, selected.c_str());
    }
    if (!sequence) selected.clear();
    return sequence;
}

IWzVector2D* GetAnchor(CAvatar* avatar, int position) {
    // Both anchors descend from the character's origin chain, including the
    // rider's offset above the mount. Neither is the mount/ground VecCtrl.
    // pos=1 is face/brow-relative in stock CUser::LoadLayer and CMS metadata.
    if (position == 1) {
        return *reinterpret_cast<IWzVector2D**>(
            reinterpret_cast<BYTE*>(avatar) + 0x10B4);
    }
    return avatar->m_pBodyOrigin;
}

void BindLayer(CAvatar* avatar, AvatarEffect& state) {
    IWzVector2D* anchor = GetAnchor(avatar, state.position);
    IWzGr2DLayer* overlay = avatar->m_pLayerUnderFace;
    if (!state.layer) return;
    if (!anchor || !overlay) {
        state.anchor = nullptr;
        state.overlay = nullptr;
        return;
    }
    if (state.anchor.GetInterfacePtr() != anchor) {
        state.layer->origin = Ztl_variant_t(static_cast<IUnknown*>(anchor));
        state.anchor = anchor;
    }
    if (state.overlay.GetInterfacePtr() != overlay) {
        state.layer->overlay = Ztl_variant_t(static_cast<IUnknown*>(overlay));
        state.layer->z = state.z;
        state.overlay = overlay;
    }
}

void CreateLayer(CAvatar* avatar, AvatarEffect& state, IWzProperty* sequence) {
    // Match v83's property LoadLayer (0x0043EA3E): an empty layer is
    // requested with a VT_I4 zero canvas, not VT_EMPTY. The latter is the
    // generated wrapper's default and Gr2D rejects it with E_INVALIDARG.
    // Apply the sequence z after binding the character overlay, as stock does.
    IWzGr2DLayerPtr layer = get_gr()->CreateLayer(
        0, 0, 0, 0, 0, LayerInteger(0), vtEmpty);

    layer->visible = 0;
    int frames = 0;
    for (; frames < kMaxFrames; ++frames) {
        wchar_t key[16];
        swprintf_s(key, L"%d", frames);
        Ztl_variant_t frame = sequence->item[key];
        IUnknown* unknown = frame.GetUnknown();
        if (!unknown) break;
        IWzCanvasPtr canvas;
        _com_util::CheckError(unknown->QueryInterface(
            __uuidof(IWzCanvas), reinterpret_cast<void**>(&canvas)));
        IWzPropertyPtr metadata = canvas->property;
        const int delay = Integer(metadata, L"delay", 120);
        if (delay <= 0 || delay > 60000) _com_issue_error(E_INVALIDARG);

        layer->InsertCanvas(canvas, LayerInteger(delay),
            LayerInteger(Integer(metadata, L"a0", -1)),
            LayerInteger(Integer(metadata, L"a1", -1)),
            LayerInteger(Integer(metadata, L"z0", 0)),
            LayerInteger(Integer(metadata, L"z1", 0)));
    }
    if (frames == 0 || frames == kMaxFrames) _com_issue_error(E_INVALIDARG);

    // Install the complete layer atomically, not a half-loaded frame list.
    state.layer = layer;
    state.anchor = nullptr;
    state.overlay = nullptr;
    state.flip = state.visible = state.alpha = -1;
    state.color = 0;
    BindLayer(avatar, state);

    state.layer->Animate(GA_REPEAT);
}

void SyncLayer(CAvatar* avatar, AvatarEffect& state) {
    if (!state.layer) return;
    BindLayer(avatar, state);
    if (!state.anchor || !state.overlay) {
        state.layer->visible = 0;
        state.visible = 0;
        return;
    }

    const int flip = state.fixed ? 0 : state.overlay->flip;
    const int visible = state.overlay->visible;
    const UINT color = state.overlay->color;
    IWzVector2DPtr sourceAlpha = state.overlay->alpha;
    const int alpha = sourceAlpha ? sourceAlpha->x : 255;
    if (flip != state.flip) {
        state.layer->flip = flip;
        state.flip = flip;
    }
    if (visible != state.visible) {
        state.layer->visible = visible;
        state.visible = visible;
    }
    if (color != state.color) {
        state.layer->color = color;
        state.color = color;
    }
    if (alpha != state.alpha) {
        state.layer->alpha->RelMove(alpha, 0);
        state.alpha = alpha;
    }
}

void UpdateEffect(CAvatar* avatar) {
    const int itemId = avatar->m_avatarLook.anHairEquip[kCapeSlot];
    if (!HasMigratedEffect(itemId)) {
        g_effects.erase(avatar);
        return;
    }
    AvatarEffect& state = g_effects[avatar];
    if (state.itemId != itemId) {
        state = AvatarEffect{};
        state.itemId = itemId;
    }
    const DWORD now = GetTickCount();
    if (state.retryPending && static_cast<LONG>(now - state.nextRetry) < 0) return;
    state.retryPending = false;
    if (!get_rm() || !get_gr()) return;
    if (!state.effect) {
        LoadEffect(state);
        if (!state.effect) {
            state.retryPending = true;
            state.nextRetry = now + kRetryMs;
            return;
        }
        state.action = -1;
    }
    const int action = avatar->GetCurrentAction(nullptr);
    // The native client hides normal equipment while morphed/forcing a
    // different appearance. Do not leave an independently owned cape behind.
    const bool hidden = avatar->m_bForcingAppearance ||
        *reinterpret_cast<int*>(reinterpret_cast<BYTE*>(avatar) + 0x4A0) != 0;
    if (hidden || action < 0 || action >= kActionCount) {
        if (state.layer) state.layer->visible = 0;
        state.visible = 0;
        return;
    }
    const int ridingId = avatar->m_nRidingVehicleID;
    if (state.action != action || state.ridingId != ridingId) {
        std::wstring selected;
        const std::wstring name = ActionName(action);
        IWzPropertyPtr sequence = SelectSequence(state, name, selected);
        state.ridingId = ridingId;
        // Compare the RESOLVED path: stand->walk falling back to default
        // must not restart the independent animation on every action change.
        if (selected != state.selected || (sequence && !state.layer)) {
            state.layer = nullptr;
            state.anchor = nullptr;
            state.overlay = nullptr;
            state.selected = selected;
            if (sequence) {
                state.position = Integer(sequence, L"pos", Integer(state.effect, L"pos", 0));
                state.fixed = Integer(sequence, L"fixed", Integer(state.effect, L"fixed", 0));
                state.z = Integer(sequence, L"z", Integer(state.effect, L"z", -2));
                if (state.position != 0 && state.position != 1) _com_issue_error(E_INVALIDARG);
                CreateLayer(avatar, state, sequence);
            }
        }
        state.action = action;
    }
    SyncLayer(avatar, state);
    state.reportedError = false;
}

void __fastcall UpdateHook(CAvatar* avatar, void*) {
    g_update(avatar);
    if (g_inUpdate) return;
    struct Guard {
        Guard() { g_inUpdate = true; }
        ~Guard() { g_inUpdate = false; }
    } guard;
    try {
        UpdateEffect(avatar);
    } catch (const _com_error& error) {
        auto found = g_effects.find(avatar);
        if (found != g_effects.end()) {
            AvatarEffect& state = found->second;
            state.layer = nullptr;
            state.anchor = nullptr;
            state.overlay = nullptr;
            state.action = -1;
            state.retryPending = true;
            state.nextRetry = GetTickCount() + kRetryMs;
            if (!state.reportedError) {
                Logger::WriteFormat("[EquipEff] item=%d HRESULT=%08lX retry=5s\r\n",
                                    state.itemId, error.Error());
                state.reportedError = true;
            }
        }
    }
}

void* __fastcall DestructorHook(CAvatar* avatar, void*) {
    g_effects.erase(avatar);
    return g_destructor(avatar);
}
} // namespace

bool HookEquipEffects() {
    if (g_installed) return true;
    static_assert(sizeof(void*) == 4, "Equip effects require the v83 Win32 client");
    const BYTE updateBytes[] = {0xB8, 0xF6, 0xC1, 0xA7, 0x00, 0xE8, 0xE8, 0xE8, 0x60, 0x00};
    const BYTE destructorBytes[] = {0xB8, 0xAA, 0xBE, 0xA7, 0x00, 0xE8, 0x72, 0x0A, 0x61, 0x00};
    if (memcmp(reinterpret_cast<void*>(kUpdate), updateBytes, sizeof(updateBytes)) ||
        memcmp(reinterpret_cast<void*>(kDestructor), destructorBytes, sizeof(destructorBytes))) {
        Logger::WriteFormat("[EquipEff] hooks=SKIPPED client bytes mismatch\r\n");
        return false;
    }
    if (!Memory::SetHook(true, reinterpret_cast<void**>(&g_destructor),
                         reinterpret_cast<void*>(DestructorHook))) return false;
    if (!Memory::SetHook(true, reinterpret_cast<void**>(&g_update),
                         reinterpret_cast<void*>(UpdateHook))) {
        Memory::SetHook(false, reinterpret_cast<void**>(&g_destructor),
                        reinterpret_cast<void*>(DestructorHook));
        return false;
    }
    g_installed = true;
    Logger::WriteFormat("[EquipEff] hooks=OK range=1102097-1103241 migratedEffects=301 "
                        "banks=EquipEff/ItemEff anchor=character backDefault=back-facing\r\n");
    return true;
}
