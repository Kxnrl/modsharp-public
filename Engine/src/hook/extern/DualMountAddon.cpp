/* 
 * ModSharp
 * Copyright (C) 2023-2026 Kxnrl. All Rights Reserved.
 *
 * This file is part of ModSharp.
 * ModSharp is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * ModSharp is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with ModSharp. If not, see <https://www.gnu.org/licenses/>.
 */

#include "gamedata.h"
#include "global.h"
#include "hook/installer.h"
#include "hook/network.h"
#include "logging.h"
#include "manager/ConVarManager.h"
#include "manager/HookManager.h"
#include "sdkproxy.h"
#include "steamworks.h"
#include "strtool.h"

#include "cstrike/interface/IFileSystem.h"
#include "cstrike/interface/INetChannel.h"
#include "cstrike/interface/INetwork.h"
#include "cstrike/type/CHostState.h"
#include "cstrike/type/CNetworkGameServer.h"
#include "cstrike/type/CServerSideClient.h"
#include "cstrike/type/CUtlString.h"
#include "cstrike/type/KeyValues.h"

#include <proto/networkbasetypes.pb.h>

#include <safetyhook.hpp>

#include <optional>

// #define DUAL_ADDON_ASSERT

constexpr int32_t NET_MESSAGE_ID_SIGNON = 7;
constexpr double  DUAL_ADDON_TIMEOUT    = 20;
constexpr double  BYPASS_ADDON_TIMEOUT  = 600;

enum class DualAddonPhase : uint8_t
{
    // Connect #1: dual addon stripped from S2C_CONNECTION; awaiting SIGNONSTATE_CHANGELEVEL(dualId).
    NeedDualDownload,
    // SIGNONSTATE_CHANGELEVEL(dualId) queued on Connect #1; awaiting Connect #2.
    DownloadingDual,
    // Full addon list sent on Connect #2 (or verified bypass); awaiting OnClientConnectPre.
    AdmittedConnect2,
};

struct DualAddonClientState
{
    DualAddonPhase     phase             = DualAddonPhase::NeedDualDownload;
    const INetChannel* connect1NetChan   = nullptr;
    const INetChannel* connect2NetChan   = nullptr;
    bool               strippedReplySent = false;
    double             sentAt            = 0.0;
};

static std::unordered_map<SteamId_t, DualAddonClientState> s_PendingMountClient;
static std::unordered_map<SteamId_t, double>               s_BypassCheckingTime;
static bool                                                s_IsOfficialWorkshopMap = false;
static bool                                                s_bReconnectionRequired = false;
static std::string                                         s_CurrentWorkshopMap;
static std::string                                         s_ActiveDualAddon;

static bool IsBypassChecking(SteamId_t steamid)
{
    const auto data = s_BypassCheckingTime.find(steamid);
    if (data == s_BypassCheckingTime.end())
        return false;

    if ((Plat_FloatTime() - data->second) < BYPASS_ADDON_TIMEOUT)
        return true;

    s_BypassCheckingTime.erase(steamid);
    return false;
}

static CServerSideClient* GetPendingClient(const INetChannel* pNetChan)
{
    if (!sv || !pNetChan)
        return nullptr;

    const auto pClients = sv->GetClients();

    if (!pClients)
        return nullptr;

    for (int i = pClients->Count() - 1; i >= 0; i--)
    {
        const auto client = pClients->Element(i);
        if (client && client->GetNetChannel() == pNetChan)
            return client;
    }

    return nullptr;
}

// Strips the dual addon token after slot #0; returns nullopt if absent or already in slot #0.
static std::optional<std::string> BuildStrippedAddonList(const char* pszOriginalAddons, const std::string& dualAddonStr)
{
    if (!pszOriginalAddons || pszOriginalAddons[0] == '\0' || dualAddonStr.empty())
        return std::nullopt;

    if (strchr(pszOriginalAddons, ',') == nullptr)
        return std::nullopt;

    auto tokens = StringSplit(pszOriginalAddons, ",");
    if (tokens.size() <= 1 || tokens[0] == dualAddonStr || std::erase(tokens, dualAddonStr) == 0)
        return std::nullopt;

    return StringJoin(tokens, ",");
}

// True while Connect #1 (already stripped) or Connect #2 (already admitted) is still live on its channel.
static bool IsLiveHandshake(SteamId_t steamId, const DualAddonClientState& state)
{
    const INetChannel* pNetChan = (state.phase == DualAddonPhase::AdmittedConnect2)
        ? state.connect2NetChan
        : (state.strippedReplySent ? state.connect1NetChan : nullptr);

    if (!pNetChan)
        return false;

    const auto* pClient = GetPendingClient(pNetChan);
    return pClient && !pClient->IsFakeClient() && pClient->IsConnected() && pClient->GetSteamId() == steamId;
}

BeginStaticHookScope(HostStateRequest)
{
    DeclareStaticDetourHook(HostStateRequest, void, (void* a1, CHostStateRequest* pRequest))
    {
        s_IsOfficialWorkshopMap = false;
        s_bReconnectionRequired = false;
        s_CurrentWorkshopMap.clear();
        s_ActiveDualAddon.clear();
        s_PendingMountClient.clear();

        const auto addonId = GetDualAddonId();
        if (addonId == 0)
            return HostStateRequest(a1, pRequest);

        LOG("HostStateRequest -> Addons=[%s] LevelName=[%s] ChangeLevel=[%s]", pRequest->m_Addons.Get(), pRequest->m_LevelName.Get(), BooleanSTR(pRequest->m_bChangeLevel));

        if (auto kv = pRequest->m_pKV; kv != nullptr)
        {
            const std::string kv_name = kv->GetName();
            if (kv_name.starts_with("map_workshop")) // default is 'ChangeLevel'
            {
                s_CurrentWorkshopMap    = kv->GetString("customgamemode", "");
                s_bReconnectionRequired = !s_CurrentWorkshopMap.empty();

#ifdef DUAL_ADDON_ASSERT
                LOG("HostStateRequest -> kv = %s -> map_workshop = %s", kv_name.c_str(), s_CurrentWorkshopMap.c_str());
#endif
            }
            else
            {
#ifdef DUAL_ADDON_ASSERT
                LOG("HostStateRequest -> kv = %s ", kv_name.c_str());
                kv->SaveToFile(g_pFullFileSystem, "HostStateRequest.kv", "GAME", true);
#endif
            }
        }
        else if (const std::string sOriginalAddonString = pRequest->m_Addons.Get();
                 !pRequest->m_LevelName.IsEmpty() && pRequest->m_bChangeLevel && !sOriginalAddonString.empty() && StrIsNumber(sOriginalAddonString))
        {
            s_CurrentWorkshopMap    = sOriginalAddonString;
            s_bReconnectionRequired = true;

#ifdef DUAL_ADDON_ASSERT
            LOG("HostStateRequest -> kv = %s -> addons = %s", "nullptr", sOriginalAddonString.c_str());
#endif
        }

        // 这里不能用pRequest->m_Addon
        // 因为有时候如果从de_mirage换成官方的第三方图，比如cs_agency
        // m_Addon不会带cs_agency而是DualAddonId
        // 导致客户端不会加载cs_agency，从而出现材质缺失的情况
        if (!pRequest->m_LevelName.IsEmpty()
            && g_pFullFileSystem->IsDirectory(pRequest->m_LevelName.Get(), "OFFICIAL_ADDONS")
            && g_pFullFileSystem->FileExists(FString("%s/%s_dir.vpk", pRequest->m_LevelName.Get(), pRequest->m_LevelName.Get()), "OFFICIAL_ADDONS"))
        {
            s_CurrentWorkshopMap    = pRequest->m_LevelName.Get();
            s_IsOfficialWorkshopMap = true;
            s_bReconnectionRequired = false;
        }

        std::vector<std::string> addons{};
        const auto addonIdString = std::to_string(addonId);

        if (!s_CurrentWorkshopMap.empty() && strcasecmp(addonIdString.c_str(), s_CurrentWorkshopMap.c_str()) == 0)
        {
            addons.emplace_back(addonIdString);
        }
        else if (s_IsOfficialWorkshopMap)
        {
            if (std::ranges::find(addons, addonIdString) == addons.end())
                addons.emplace_back(addonIdString);

            if (!s_CurrentWorkshopMap.empty() && std::ranges::find(addons, s_CurrentWorkshopMap) == addons.end())
                addons.emplace_back(s_CurrentWorkshopMap);
        }
        else
        {
            if (!s_CurrentWorkshopMap.empty() && std::ranges::find(addons, s_CurrentWorkshopMap) == addons.end())
                addons.emplace_back(s_CurrentWorkshopMap);

            if (std::ranges::find(addons, addonIdString) == addons.end())
                addons.emplace_back(addonIdString);
        }

        s_ActiveDualAddon       = addonIdString;
        s_bReconnectionRequired = s_bReconnectionRequired && !s_CurrentWorkshopMap.empty() && addons.size() > 1;

        pRequest->m_Addons = StringJoin(addons, ",").c_str();

        LOG("HostStateRequest --> Addons -> [%s]\n  -> current_workshop_map   = %s\n  -> official_workshop_map  = %s\n  -> request_reconnection   = %s",
            pRequest->m_Addons.Get(),
            s_CurrentWorkshopMap.c_str(),
            BooleanSTR(s_IsOfficialWorkshopMap),
            BooleanSTR(s_bReconnectionRequired));

        HostStateRequest(a1, pRequest);
    }
}

BeginStaticHookScope(ReplyConnection)
{
    DeclareStaticDetourHook(ReplyConnection, void, (CNetworkGameServer * pServer, CServerSideClient * pClient))
    {
        if (s_ActiveDualAddon.empty() || !s_bReconnectionRequired || !pServer || !pClient || !sv || pServer != sv)
            return ReplyConnection(pServer, pClient);

        if (pClient->IsFakeClient() || pClient->IsHltv())
            return ReplyConnection(pServer, pClient);

        const auto steamId  = pClient->GetSteamId();
        const auto pNetChan = pClient->GetNetChannel();
        if (steamId == 0 || !pNetChan)
            return ReplyConnection(pServer, pClient);

        const auto now        = Plat_FloatTime();
        const auto it         = s_PendingMountClient.find(steamId);
        const bool hasPending = it != s_PendingMountClient.end();

        auto admitFullList = [&]() {
            s_PendingMountClient[steamId] = DualAddonClientState {
                .phase           = DualAddonPhase::AdmittedConnect2,
                .connect2NetChan = pNetChan,
            };
        };

        auto isLiveDualActive = []() {
            const auto liveDualId = GetDualAddonId();
            return liveDualId != 0 && std::to_string(liveDualId) == s_ActiveDualAddon;
        };

        // 1. Connect #1 retry: replay stripped reply so it is never mistaken for Connect #2.
        const bool isConnect1Retry = hasPending
            && it->second.connect1NetChan == pNetChan
            && (it->second.phase == DualAddonPhase::NeedDualDownload
                || (it->second.phase == DualAddonPhase::DownloadingDual && pClient->GetTimeConnected() > 0.0f));

        if (!isConnect1Retry)
        {
            // 2. Connect #2 retry: keep sending the full list for this live connection.
            if (hasPending && it->second.phase == DualAddonPhase::AdmittedConnect2 && it->second.connect2NetChan == pNetChan)
                return ReplyConnection(pServer, pClient);

            // 3. Runtime disable/switch via SetDualAddonId(): do not start a new stripped session.
            if (!isLiveDualActive())
                return ReplyConnection(pServer, pClient);

            // 4. Verified bypass: refresh and record as AdmittedConnect2 so a Purge before
            // OnClientConnectPre cannot redirect an already-mounted dual VPK.
            if (IsBypassChecking(steamId))
            {
                auto& bypassTime = s_BypassCheckingTime[steamId];
                if (now > bypassTime)
                    bypassTime = now;
                admitFullList();
                return ReplyConnection(pServer, pClient);
            }

            // 5. Fresh Connect #2 within reconnect window: admit with full addon list.
            if (hasPending
                && it->second.phase == DualAddonPhase::DownloadingDual
                && (now - it->second.sentAt) < DUAL_ADDON_TIMEOUT)
            {
                admitFullList();
                return ReplyConnection(pServer, pClient);
            }
        }

        // 6. Connect #1 (fresh or retry): temporarily strip the dual addon from S2C_CONNECTION so
        // the client does not mount a stale local VPK before addondownload updates it.
        auto* addons = pServer->GetAddons();
        if (!addons)
        {
            admitFullList();
            return ReplyConnection(pServer, pClient);
        }

        std::string original = addons->Get();
        const auto  stripped = BuildStrippedAddonList(original.c_str(), s_ActiveDualAddon);
        if (!stripped.has_value())
        {
            admitFullList();
            return ReplyConnection(pServer, pClient);
        }

        if (isConnect1Retry)
        {
            it->second.strippedReplySent = true;
        }
        else
        {
            s_PendingMountClient[steamId] = DualAddonClientState {
                .phase             = DualAddonPhase::NeedDualDownload,
                .connect1NetChan   = pNetChan,
                .strippedReplySent = true,
            };
        }

#ifdef DUAL_ADDON_ASSERT
        LOG("ReplyConnection -> %llu Connect #1%s (chan=%p) stripped [%s] -> [%s]",
            steamId, isConnect1Retry ? " retry" : "", pNetChan, original.c_str(), stripped->c_str());
#endif

        addons->Set(stripped->c_str());
        ReplyConnection(pServer, pClient);
        addons->Set(original.c_str());
    }
}

BeginMemberHookScope(INetChannel)
{
    DeclareMemberDetourHook(SendNetMessage, bool, (INetChannel * pNetChannel, CNetMessagePB<CNETMsg_SignonState> * pData, int a4))
    {
        if (s_bBypassNetMessageHook)
            return SendNetMessage(pNetChannel, pData, a4);

        const auto pInfo = pData->GetNetMessage();

        if (pInfo->m_MessageId != NET_MESSAGE_ID_SIGNON || !s_bReconnectionRequired || s_ActiveDualAddon.empty())
            return SendNetMessage(pNetChannel, pData, a4);

#ifdef DUAL_ADDON_ASSERT
        LOG("SignonState State=%d Addons=[%s]", pData->signon_state(), pData->addons().c_str());
#endif

        const auto pClient = GetPendingClient(pNetChannel);
        if (!pClient)
            return SendNetMessage(pNetChannel, pData, a4);

        const auto liveDualId = GetDualAddonId();

        // HACK Valve 24/7/27更新损坏了这个, 如果你在服务器里的时候, 因为原生换图下发了2个或以上的ID, 客户端会直接卡住
        if (pData->signon_state() == SIGNONSTATE_CHANGELEVEL && strchr(pData->addons().c_str(), ',') != nullptr)
        {
            if (liveDualId != 0)
            {
                if (auto vecAddons = StringSplit(pData->addons().c_str(), ","); !vecAddons.empty() && !s_IsOfficialWorkshopMap)
                {
#ifdef DUAL_ADDON_ASSERT
                    LOG("Override addon: %s -> %s", pData->addons().c_str(), vecAddons[0].c_str());
#endif
                    pData->set_addons(vecAddons[0]);
                }
            }
            return SendNetMessage(pNetChannel, pData, a4);
        }

        if (pData->signon_state() != SIGNONSTATE_CHANGELEVEL
            && !pClient->IsFakeClient()
            && !pClient->IsHltv())
        {
            const auto steamId = pClient->GetSteamId();
            const auto it      = s_PendingMountClient.find(steamId);
            if (it != s_PendingMountClient.end()
                && it->second.phase != DualAddonPhase::AdmittedConnect2
                && it->second.connect1NetChan == pNetChannel
                && (it->second.strippedReplySent || (liveDualId != 0 && !IsBypassChecking(steamId))))
            {
                const std::string redirectAddon = it->second.strippedReplySent
                    ? s_ActiveDualAddon
                    : std::to_string(liveDualId);

#ifdef DUAL_ADDON_ASSERT
                LOG("Sending addon %s to client %s <%llu> -> %d",
                    redirectAddon.c_str(), pClient->GetName(), steamId, pData->signon_state());
#endif

                pData->set_addons(redirectAddon);
                pData->set_signon_state(SIGNONSTATE_CHANGELEVEL);

                const bool sent = SendNetMessage(pNetChannel, pData, a4);
                if (sent)
                {
                    if (const auto postIt = s_PendingMountClient.find(steamId);
                        postIt != s_PendingMountClient.end()
                        && postIt->second.phase == DualAddonPhase::NeedDualDownload
                        && postIt->second.connect1NetChan == pNetChannel)
                    {
                        postIt->second.phase  = DualAddonPhase::DownloadingDual;
                        postIt->second.sentAt = Plat_FloatTime();
                    }
                }
                return sent;
            }
        }

        return SendNetMessage(pNetChannel, pData, a4);
    }
}

static void OnClientConnectPre(PlayerSlot_t slot, const char* name, SteamId_t steamId, bool bot)
{
    if (bot || steamId == 0)
        return;

    if (s_ActiveDualAddon.empty())
        return;

    const auto pClient = sv ? sv->GetClientSafety(slot) : nullptr;
    if (!pClient)
    {
        LogInfo("DualMountAddon::OnClientConnectPre -> %s <%llu> with nullptr", name, steamId);
        return;
    }

    if (!s_bReconnectionRequired)
    {
        s_PendingMountClient.erase(steamId);
        return;
    }

    AssertBool(pClient->GetSteamId() == steamId);

    const auto now            = Plat_FloatTime();
    const auto pNetChan       = pClient->GetNetChannel();
    const auto it             = s_PendingMountClient.find(steamId);
    const bool hasPending     = it != s_PendingMountClient.end();
    const bool isLiveConnect1 = hasPending && pNetChan != nullptr && it->second.connect1NetChan == pNetChan;

    // Keep Connect #1 pending when S2C_CONNECTION was stripped so SendNetMessage still redirects
    // and live DownloadingDual retries keep replaying the stripped reply even after an override.
    if (isLiveConnect1
        && it->second.strippedReplySent
        && (it->second.phase == DualAddonPhase::NeedDualDownload || it->second.phase == DualAddonPhase::DownloadingDual))
    {
        return;
    }

    // Complete admitted Connect #2 without shortening an existing longer override.
    if (hasPending
        && it->second.phase == DualAddonPhase::AdmittedConnect2
        && pNetChan != nullptr
        && it->second.connect2NetChan == pNetChan)
    {
#ifdef DUAL_ADDON_ASSERT
        LOG("Client %s <%llu> Connect #2 completed (chan=%p)", name, steamId, pNetChan);
#endif
        s_PendingMountClient.erase(it);
        auto& bypassTime = s_BypassCheckingTime[steamId];
        if (now > bypassTime)
            bypassTime = now;
        return;
    }

    if (IsBypassChecking(steamId) || GetDualAddonId() == 0)
    {
        s_PendingMountClient.erase(steamId);
        return;
    }

    // Fallback when ReplyConnection hook is skipped: track Connect #1 / admit Connect #2 here.
    if (hasPending
        && it->second.phase == DualAddonPhase::DownloadingDual
        && !isLiveConnect1
        && (now - it->second.sentAt) < DUAL_ADDON_TIMEOUT)
    {
#ifdef DUAL_ADDON_ASSERT
        LOG("Client %s <%llu> reconnected within window (chan=%p)", name, steamId, pNetChan);
#endif
        s_PendingMountClient.erase(it);
        auto& bypassTime = s_BypassCheckingTime[steamId];
        if (now > bypassTime)
            bypassTime = now;
    }
    else if (!isLiveConnect1)
    {
#ifdef DUAL_ADDON_ASSERT
        LOG("Client %s <%llu> will retry for dual addon (chan=%p)", name, steamId, pNetChan);
#endif
        s_PendingMountClient[steamId] = DualAddonClientState {
            .phase           = DualAddonPhase::NeedDualDownload,
            .connect1NetChan = pNetChan,
        };
    }
}

void InstallDualMountAddonHooks()
{
    g_pHookManager->Hook_ClientConnect(HookType_Pre, OnClientConnectPre);

    static double s_flNextUpdate;
    g_pHookManager->Hook_GameFrame(HookType_Post, [](const bool s, bool f, bool l) {
        if (!sv)
            return;

        const auto flTime = Plat_FloatTime();
        if (flTime <= s_flNextUpdate)
            return;

        s_flNextUpdate = flTime + 1.0;

        const auto pClients = sv->GetClients();
        if (!pClients)
            return;

        for (auto i = pClients->Count() - 1; i >= 0; i--)
        {
            const auto pClient = pClients->Element(i);
            if (!pClient || !pClient->IsInGame() || pClient->IsFakeClient())
                continue;

            const auto steamId = pClient->GetSteamId();
            if (const auto find = s_BypassCheckingTime.find(steamId); find != s_BypassCheckingTime.end() && find->second > flTime)
                continue;

            s_BypassCheckingTime[steamId] = flTime;
        }
    });

    SHOOK(HostStateRequest);
    int32_t        addonsOffset = -1;
    std::uintptr_t replyConn    = 0;
    if (g_pGameData->GetOffset("CNetworkGameServer::m_Addons", &addonsOffset) && addonsOffset > 0
        && g_pGameData->GetAddress("ReplyConnection", replyConn))
        SHOOK(ReplyConnection, {.address = reinterpret_cast<void*>(replyConn)});
    else
        WARN("DualMountAddon: ReplyConnection or CNetworkGameServer::m_Addons unavailable, skipping hook");
    HOOK(INetChannel, SendNetMessage);
}

// Called from CNetworkGameServer::DisconnectClient before the engine tears down the client's
// net channel (covering loading-stage disconnects that bypass Hook_ClientDisconnect).
void DualMountAddonOnClientDisconnect(const CServerSideClient* pClient)
{
    if (!pClient)
        return;

    const auto steamId = pClient->GetSteamId();
    if (steamId == 0)
        return;

    const auto it = s_PendingMountClient.find(steamId);
    if (it == s_PendingMountClient.end())
        return;

    const auto pNetChan = pClient->GetNetChannel();
    if (!pNetChan)
        return;

    if (it->second.connect1NetChan == pNetChan)
        it->second.connect1NetChan = nullptr;

    if (it->second.connect2NetChan == pNetChan)
        s_PendingMountClient.erase(it);
}

// Keep live Connect #1 / Connect #2 handshake entries intact across external overrides and purges.
void DualMountAddonOverrideClientCheck(SteamId_t steamId, double time)
{
    s_BypassCheckingTime[steamId] = time;

    if (const auto it = s_PendingMountClient.find(steamId);
        it != s_PendingMountClient.end() && !IsLiveHandshake(steamId, it->second))
    {
        s_PendingMountClient.erase(it);
    }
}

void DualMountAddonPurgeClientCheck()
{
    s_BypassCheckingTime.clear();

    std::erase_if(s_PendingMountClient, [](const auto& entry) {
        return !IsLiveHandshake(entry.first, entry.second);
    });
}
