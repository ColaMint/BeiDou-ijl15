// dllmain.cpp : Defines the entry point for the DLL application.
#include "stdafx.h"
#include "NMCO.h"
#include "ijl15.h"
#include "INIReader.h"
#include "ReplacementFuncs.h"
#include <comutil.h>
#include "BossHP.h"
#include "HpMpAlert.h"
#include "PacketDispatcher.h"
#include "ShopBuyback.h"
#include "WeatherSystem.h"
#include "weather.h"
#include "d3d8to9.h"
#include "ExceptionLogger.h"
#include "ResManCacheHook.h"
#include "NameSpaceStreamingHook.h"
#include "MapleTVMediaHook.h"
#include "MissingSoundHook.h"
#include "LargePetLayerHook.h"
#include "PetEquipGuard.h"
#include "ShadowPartnerHook.h"
#include "EquipEffectHook.h"
#include "CanvasFormatHook.h"
#include "Logger.h"
#pragma comment(lib, "ws2_32.lib")

void CreateConsole() {
	AllocConsole();
	FILE* stream;
	freopen_s(&stream, "CONOUT$", "w", stdout); //CONOUT$
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD  ul_reason_for_call, LPVOID lpReserved)
{
	switch (ul_reason_for_call) {
	case DLL_PROCESS_ATTACH:
	{
		Logger::Reset();
		//CreateConsole();	//console for devs, use this to log stuff if you want

		INIReader reader("config.ini");
		bool resManCacheExpiry = true;
		int resManRetainTimeMs = 60000;
		int resManNameSpaceCacheTimeMs = 60000;
		bool nameSpaceStreaming = true;
		int nameSpaceStreamingReadAheadKiB = 32;
		int nameSpaceStreamingSmallFileCacheMiB = 16;
		bool fixRefreshRate = false;
		bool disableMapleTVMedia = true;
		bool skipMissingSounds = true;
		bool largePetBehindEntities = true;
		bool petEquipMaskGuard = true;
		int largePetSizeThreshold = 100;
		if (reader.ParseError() == 0) {
			Client::m_nGameWidth = reader.GetInteger("general", "width", 1280);
			Client::m_nGameHeight = reader.GetInteger("general", "height", 720);
			Client::MsgAmount = reader.GetInteger("general", "MsgAmount", 26);
			Client::CustomLoginFrame = reader.GetBoolean("general", "CustomLoginFrame", true);
			Client::WindowedMode = reader.GetBoolean("general", "WindowedMode", true);
			Client::RemoveLogos = reader.GetBoolean("general", "RemoveLogos", true);
			Client::bigLoginFrame = reader.GetBoolean("general", "bigLoginFrame", false);
			Client::SwitchChinese = reader.GetBoolean("general", "SwitchChinese", false);
			Memory::UseVirtuProtect = reader.GetBoolean("general", "UseVirtuProtect", true);
			Client::fixWine = reader.GetBoolean("general", "fixWine", false);
			g_weatherSystemEnabled = reader.GetBoolean("optional", "weatherSystem", false);
			Client::setDamageCap = reader.GetReal("optional", "setDamageCap", 199999);
			Client::setMAtkCap = reader.GetReal("optional", "setMAtkCap", 1999);
			Client::setAccCap = reader.GetReal("optional", "setAccCap", 999);
			Client::setAvdCap = reader.GetReal("optional", "setAvdCap", 999);
			Client::setAtkOutCap = reader.GetReal("optional", "setAtkOutCap", 199999);
			Client::useTubi = reader.GetBoolean("optional", "useTubi", false);
			Client::speedMovementCap = reader.GetInteger("optional", "speedMovementCap", 140);
			Client::jumpCap = reader.GetInteger("optional", "jumpCap", 123);
			Client::debug = reader.GetBoolean("debug", "debug", false);
			Client::noPassword = reader.GetBoolean("debug", "noPassword", false);
			resManCacheExpiry = reader.GetBoolean("general", "resManCacheExpiry", true);
			resManRetainTimeMs = reader.GetInteger("general", "resManRetainTimeMs", 60000);
			resManNameSpaceCacheTimeMs = reader.GetInteger(
				"general", "resManNameSpaceCacheTimeMs", 60000);
			nameSpaceStreaming = reader.GetBoolean("general", "nameSpaceStreaming", true);
			nameSpaceStreamingReadAheadKiB = reader.GetInteger(
				"general", "nameSpaceStreamingReadAheadKiB", 32);
			nameSpaceStreamingSmallFileCacheMiB = reader.GetInteger(
				"general", "nameSpaceStreamingSmallFileCacheMiB", 16);
			fixRefreshRate = reader.GetBoolean("general", "fixRefreshRate", false);
			disableMapleTVMedia = reader.GetBoolean(
				"general", "disableMapleTVMedia", true);
			skipMissingSounds = reader.GetBoolean(
				"general", "skipMissingSounds", true);
			largePetBehindEntities = reader.GetBoolean(
				"optional", "largePetBehindEntities", true);
			petEquipMaskGuard = reader.GetBoolean("optional", "petEquipMaskGuard", true);
			largePetSizeThreshold = reader.GetInteger(
				"optional", "largePetSizeThreshold", 100);
			Client::imeType = reader.GetInteger("general", "imeType", 1);
			ownLoginFrame = reader.GetBoolean("optional", "ownLoginFrame", false);
			ownCashShopFrame = reader.GetBoolean("optional", "ownCashShopFrame", false);
			EzorsiaV2WzIncluded = reader.GetBoolean("general", "EzorsiaV2WzIncluded", true);
			Client::ServerIP_AddressFromINI = reader.Get("general", "ServerIP_Address", "127.0.0.1");
			Client::serverIP_Port = reader.GetInteger("general", "serverIP_Port", 8484);
			Client::climbSpeedAuto = reader.GetBoolean("optional", "climbSpeedAuto", false);
			Client::climbSpeed = reader.GetFloat("optional", "climbSpeed", 1.0);
			Client::talkRepeat = reader.GetBoolean("optional", "talkRepeat", false);
			Client::talkTime = reader.GetInteger("optional", "talkTime", 2000);
			Client::fullScreenPetLooting = reader.GetBoolean("optional", "fullScreenPetLooting", false);
			Client::closeRangeShooting = reader.GetBoolean("optional", "closeRangeShooting", false);
			Client::dropCashItem = reader.GetBoolean("optional", "dropCashItem", false);
			Client::ignoreGender = reader.GetBoolean("optional", "ignoreGender", false);
			Client::freeSPAllocation = reader.GetBoolean("optional", "freeSPAllocation", false);
			Client::nonStopAttack = reader.GetBoolean("optional", "nonStopAttack", false);
			Client::instantTextDisplay = reader.GetBoolean("optional", "instantTextDisplay", false);
			Client::auctionMinPrice = reader.GetInteger("optional", "auctionMinPrice", 110);
			Client::auctionMaxPrice = reader.GetInteger("optional", "auctionMaxPrice", 9999999);
			Client::auctionTaxFree = reader.GetBoolean("optional", "auctionTaxFree", false);
		}

		// This bypasses an unsafe adapter-list walk used while entering the game.
		// Apply it before installing packet and weather detours so no game path can
		// reach 0x005FCE38 during the longer hook-initialisation window.
		Client::FixWine();
		if (Client::fixWine) {
			// The loop back-edge at 0x005FCECA jumps directly here and bypasses
			// FixWine's 0x005FCE32 entry patch. This is the faulting dereference.
			Memory::PatchJump(0x005FCE38, 0x005FCED0);
		}

		Hook_CreateMutexA(true); //multiclient //ty darter, angel, and alias!
		HookCreateWindowExA(true); //default ezorsia
		HookGetModuleFileName(true); //default ezorsia
		HookPcCreateObject_IWzResMan(true);
		HookPcCreateObject_IWzNameSpace(true);
		HookPcCreateObject_IWzFileSystem(true);
		HookCWvsApp__Dir_BackSlashToSlash(true);
		HookCWvsApp__Dir_upDir(true);
		Hookbstr_ctor(true);
		HookIWzFileSystem__Init(true);
		HookIWzNameSpace__Mount(true);
		HookNameSpaceStreaming(
			nameSpaceStreaming,
			static_cast<DWORD>(nameSpaceStreamingReadAheadKiB > 0
				? nameSpaceStreamingReadAheadKiB : 0),
			static_cast<DWORD>(nameSpaceStreamingSmallFileCacheMiB > 0
				? nameSpaceStreamingSmallFileCacheMiB : 0));
		HookMapleTVMedia(disableMapleTVMedia);
		HookCanvasFormats();
		HookEquipEffects();
		HookMissingSoundGuard(skipMissingSounds);
		HookLargePetLayer(largePetBehindEntities, largePetSizeThreshold);
		HookPetEquipGuard(petEquipMaskGuard);
		HookShadowPartnerHighestLevel();
		HookResourceInitialization(
			resManCacheExpiry, resManRetainTimeMs, resManNameSpaceCacheTimeMs,
			Client::debug);
		Hook_StringPool__GetString(true); //hook stringpool modification //ty !! popcorn //ty darter
		Hook_lpfn_NextLevel(true);
		HookSaveGlobal(true);
		if (Client::debug) {
			HookExceptionLogger(true);
		}
		HookPacketDispatcher(true);
		ShopBuyback::ApplyHooks(true);
		//Hook_get_unknown(true);
		//Hook_get_resource_object(true); //helper function hooks  //ty teto for helping me get started
		//Hook_com_ptr_t_IWzProperty__ctor(true);
		//Hook_com_ptr_t_IWzProperty__dtor(true);

		Client::UpdateGameStartup();

		std::cout << "Applying resolution " << Client::m_nGameWidth << "x" << Client::m_nGameHeight << std::endl;
		Client::UpdateResolution();
		if (g_weatherSystemEnabled) {
			AttachWeatherMod();
			AttachWeatherWindMod();
			HookWeatherFrame(true);
		}
		Client::FixMouseWheel();
		Client::Chinese();
		Client::LongQuickSlot();
		Client::FixDateFormat();
		Client::FixItemType();
		Client::JumpCap();
		Client::FixChatPosHook();
		Client::NoPassword();
		Client::MoreHook();
		BossHP::Hook();
		Client::WorldMap();
		if (fixRefreshRate) {
			Client::RefreshRate();
		}
		//Client::FullScreenPetLooting();
		Client::CloseRangeShooting();
		Client::DropCashItem();
		Client::IgnoreGender();
		Client::FreeSPAllocation();
		Client::NonStopAttack();
		Client::InstantTextDisplay();
		ApplyD3D8To9Patch();
		std::cout << "GetModuleFileName hook created" << std::endl;
		ijl15::CreateHook(); //NMCO::CreateHook();
		std::cout << "NMCO hook initialized" << std::endl;
		break;
	}
	default: break;
	case DLL_PROCESS_DETACH:
		ExitProcess(0);
	}
	return TRUE;
}
