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

#include "bridge/forwards/forward.h"
#include "bridge/natives/ClientNatives.h"
#include "global.h"
#include "hook/installer.h"
#include "manager/ConVarManager.h"
#include "manager/HookManager.h"
#include "module.h"
#include "sdkproxy.h"

#include "CoreCLR/RuntimeProtobufMessage.h"

#include "cstrike/entity/CBaseEntity.h"
#include "cstrike/entity/CCSCustomHudLayout.h"
#include "cstrike/entity/PlayerController.h"
#include "cstrike/interface/CGameEntitySystem.h"
#include "cstrike/interface/ICvar.h"
#include "cstrike/interface/IMemAlloc.h"
#include "cstrike/interface/INetwork.h"
#include "cstrike/interface/IServerGameClient.h"
#include "cstrike/type/CBufferString.h"
#include "cstrike/type/CNetworkGameServer.h"
#include "cstrike/type/CServerSideClient.h"
#include "cstrike/type/VProf.h"

#include <proto/cstrike15_usermessages.pb.h>
#include <proto/netmessages.pb.h>

#include <safetyhook.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <string>

// #define CLIENT_HOOK_ASSERT

#ifdef CLIENT_HOOK_ASSERT
#    include "cstrike/interface/IEngineServer.h"
#    include "cstrike/type/CGlobalVars.h"
#endif

constexpr int32_t NET_MESSAGE_ID_VOICE = 47;

static CConVarBaseData* ms_log_chat              = nullptr;
static CConVarBaseData* ms_chat_block_whitespace = nullptr;
static CConVarBaseData* ms_fix_voice_chat        = nullptr;
static CConVarBaseData* ms_voice_lag_should_kick = nullptr;
static uint64_t         s_RandomSeed;
static uint64_t         s_PlayerSeed[CS_MAX_PLAYERS];
static bool             s_bClientConnectedForwarded[CS_MAX_PLAYERS];

extern void BanSteamIdInternal(uint64_t steamId, int32_t reason);

bool IsClientConnectedForwarded(const PlayerSlot_t slot)
{
    return s_bClientConnectedForwarded[slot];
}

void ClearClientConnectedForwarded(const PlayerSlot_t slot)
{
    s_bClientConnectedForwarded[slot] = false;
}

static bool ForwardClientConnected(CServerSideClient* pClient)
{
    const auto slot = pClient->GetSlot();

    s_bClientConnectedForwarded[slot] = true;
    forwards::OnClientConnected->Invoke(pClient);

    return s_bClientConnectedForwarded[slot];
}

BeginMemberHookScope(CSource2GameClients)
{
    DeclareVirtualHook(CheckConnect, bool, (IServerGameClient * pServerGameClients, PlayerSlot_t slot, const char* pszName, SteamId_t steamId, const char* pszAddress, bool bFakeClient, CBufferString* pRejectReason))
    {
        const auto pClient = sv->GetClientSafety(slot);
        if (!pClient)
        {
            LogError("CheckConnect -> %s<%llu> with nullptr", pszName, steamId);
            pRejectReason->Append("Service is unavailable!");
            return false;
        }

#ifdef CLIENT_HOOK_ASSERT
        LOG("%10s: 0x%p\n"
            "%10s: %d\n"
            "%10s: %s\n"
            "%10s: %llu\n"
            "%10s: %s\n"
            "%10s: %s\n"
            "%10s: %f\n"
            "%10s: %d\n",
            "this", pServerGameClients, "Slot", slot, "name", pszName, "SteamId", steamId, "Address", pszAddress, "Bot", BOOLVAL(bFakeClient), "flCurTime", gpGlobals->flCurTime, "Auth", BOOLVAL(pClient->IsAuthenticated()));
#endif

        g_pHookManager->Call_ClientConnect(HookType_Pre, slot, pszName, steamId, bFakeClient);

        char       rejectReason[256];
        bool       allow  = true;
        const auto action = forwards::OnClientConnect->Invoke(steamId, pszName, rejectReason, sizeof(rejectReason), &allow);

        if (action == EHookAction::SkipCallReturnOverride)
        {
            if (rejectReason[0])
            {
                LogInfo("CheckConnect -> %s<%llu> with reason: %s", pszName, steamId, rejectReason);
                pRejectReason->Append(rejectReason);
            }
            goto endCall;
        }

        if (action == EHookAction::Ignored)
        {
            // do ...
        }
        else
        {
            FatalError("OnClientConnect: unsupported hook action '%s'", EHookActionName(action));
            return false;
        }

        allow = CheckConnect(pServerGameClients, slot, pszName, steamId, pszAddress, bFakeClient, pRejectReason);

    endCall:

        if (allow)
        {
            g_pHookManager->Call_ClientConnect(HookType_Post, slot, pszName, steamId, bFakeClient);

            if (!ForwardClientConnected(pClient))
                return false;
        }
        else
        {
            LogInfo("CheckConnect -> %s<%llu> with default false", pszName, steamId);
        }

        return allow;
    }

    DeclareMemberDetourHook(Connected, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot, const char* pszName, SteamId_t steamId, const char* pszNetworkId, const char* pszAddress, bool bFakeClient))
    {
        const auto pClient = sv->GetClient(slot);
        AssertPtr(pClient);

        if (IsClientConnectedForwarded(slot))
        {
            FERROR("Slot %d is still marked as connected on a new connection, the previous session missed its disconnect forwards", slot);
            ClearClientConnectedForwarded(slot);
        }

#ifdef CLIENT_HOOK_ASSERT
        LOG("%10s: 0x%p\n"
            "%10s: %d\n"
            "%10s: %s\n"
            "%10s: %llu\n"
            "%10s: %s\n"
            "%10s: %s\n"
            "%10s: %s\n"
            "%10s: %f\n"
            "%10s: %d\n",
            "this", pServerGameClient, "Slot", slot, "name", pszName, "SteamId", steamId, "NetworkId", pszNetworkId, "Address", pszAddress, "Bot", BOOLVAL(bFakeClient), "flCurTime", gpGlobals->flCurTime, "Auth", BOOLVAL(pClient->IsAuthenticated()));
#endif

        if (bFakeClient)
            g_pHookManager->Call_ClientConnect(HookType_Pre, slot, pszName, steamId, bFakeClient);

        Connected(pServerGameClient, slot, pszName, steamId, pszNetworkId, pszAddress, bFakeClient);

        if (!bFakeClient)
            AssertBool(!pClient->IsAuthenticated());

        if (bFakeClient)
            g_pHookManager->Call_ClientConnect(HookType_Post, slot, pszName, steamId, bFakeClient);

        if (bFakeClient)
            ForwardClientConnected(pClient);
    }

    DeclareMemberDetourHook(Disconnect, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot, IServerGameClient::ENetworkDisconnectionReason eReason, const char* pszName, SteamId_t steamId, const char* pszNetworkId))
    {
#ifdef CLIENT_HOOK_ASSERT
        LOG("%10s: %d\n"
            "%10s: %d\n"
            "%10s: %s\n"
            "%10s: %llu\n"
            "%10s: %s\n"
            "%10s: %f",
            "Slot", slot, "Reason", eReason, "Name", pszName, "SteamId", steamId, "NetworkId", pszNetworkId, "flCurTime", gpGlobals->flCurTime);
#endif

        const auto pClient = sv->GetClient(slot);
        AssertPtr(pClient);

        g_pHookManager->Call_ClientDisconnect(HookType_Pre, slot, eReason, pszName, steamId);

        forwards::OnClientDisconnecting->Invoke(pClient, eReason);

        Disconnect(pServerGameClient, slot, eReason, pszName, steamId, pszNetworkId);

        g_pHookManager->Call_ClientDisconnect(HookType_Post, slot, eReason, pszName, steamId);

        forwards::OnClientDisconnected->Invoke(pClient, eReason);
        ClearClientConnectedForwarded(slot);
    }

    DeclareMemberDetourHook(FullyConnected, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot))
    {
#ifdef CLIENT_HOOK_ASSERT
        const auto pController = CCSPlayerController::FindBySlot(slot);

        LOG("%10s: 0x%p\n"
            "%10s: %d\n"
            "%10s: %s\n"
            "%10s: %llu\n"
            "%10s: %f",
            "this", pServerGameClient, "Slot", slot, "Name", pController->GetName(), "SteamId", pController->GetSteamID(), "flCurTime", gpGlobals->flCurTime);
#endif

        g_pHookManager->Call_ClientFullyConnect(HookType_Pre, slot);

        FullyConnected(pServerGameClient, slot);

        g_pHookManager->Call_ClientFullyConnect(HookType_Post, slot);
    }

    DeclareMemberDetourHook(PutInServer, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot, const char* pszName, int32_t nClientType, SteamId_t steamId))
    {
        g_pHookManager->Call_ClientPutInServer(HookType_Pre, slot, pszName, steamId);

        PutInServer(pServerGameClient, slot, pszName, nClientType, steamId);

        g_pHookManager->Call_ClientPutInServer(HookType_Post, slot, pszName, steamId);

#ifdef CLIENT_HOOK_ASSERT
        const auto pController = CCSPlayerController::FindBySlot(slot);

        LOG("%10s: 0x%p\n"
            "%10s: %d\n"
            "%10s: %s\n"
            "%10s: %llu\n"
            "%10s: %f",
            "this", pServerGameClient, "Slot", slot, "Name", pController->GetName(), "SteamId", pController->GetSteamID(), "flCurTime", gpGlobals->flCurTime);
#endif
    }

    DeclareMemberDetourHook(Active, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot, bool bLoadGame, const char* pszName, SteamId_t steamId))
    {
#ifdef CLIENT_HOOK_ASSERT
        const auto pController = CCSPlayerController::FindBySlot(slot);

        LOG("%10s: 0x%p\n"
            "%10s: %d\n"
            "%10s: %s\n"
            "%10s: %llu\n"
            "%10s: %f",
            "this", pServerGameClient, "Slot", slot, "Name", pController->GetName(), "SteamId", pController->GetSteamID(), "flCurTime", gpGlobals->flCurTime);
#endif

        g_pHookManager->Call_ClientActivate(HookType_Pre, slot, pszName, steamId);

        Active(pServerGameClient, slot, bLoadGame, pszName, steamId);

        g_pHookManager->Call_ClientActivate(HookType_Post, slot, pszName, steamId);

        forwards::OnClientActive->Invoke(sv->GetClient(slot));
    }

    DeclareVirtualHook(SettingsChanged, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot))
    {
        SettingsChanged(pServerGameClient, slot);

        const auto client = sv->GetClientSafety(slot);
        if (client == nullptr)
            return;

        forwards::OnClientSettingChanged->Invoke(client);
    }

    // 为什么用这个Hook?
    // 因为里面判断了是否是已经注册ConCommand且符合FCVAR_CHEAT | FCVAR_CLIENT_CAN_EXECUTE等判断
    DeclareMemberDetourHook(Command, void, (IServerGameClient * pServerGameClient, PlayerSlot_t slot, const CCommand* pCommand))
    {
        const auto client = sv->GetClientSafety(slot);

        if (client == nullptr)
        {
            WARN("Failed to get client for slot #%d with command \"%s\"", slot, pCommand->GetCommandString());
            return;
        }

        if (natives::client::PostCommand(client, pCommand->Arg(0), pCommand->ArgC() > 1 ? pCommand->ArgS() : nullptr) >= ECommandAction::Handled)
            return;

        Command(pServerGameClient, slot, pCommand);
    }
}

BeginMemberHookScope(CServerSideClient)
{
    DeclareMemberDetourHook(ExecuteStringCommand, bool, (CServerSideClient * pClient, CNetMessagePB<CNETMsg_StringCmd> * pConCommand))
    {
        VPROF_MS_HOOK();

        const auto pCommandString = pConCommand->command().c_str();

        if (!pCommandString || !*pCommandString)
            return false;

#ifdef CLIENT_HOOK_ASSERT
        LOG("%10s: 0%p -> %s(%d) %llu\n"
            "%10s: %s\n"
            "%10s: %f",
            "this", pClient, pClient->GetName(), pClient->GetSlot(), pClient->GetSteamId(), "Command", pCommandString, "flCurTime", gpGlobals->flCurTime);
#endif
        if (natives::client::PostCommand(pClient, pCommandString) == ECommandAction::Stopped)
            return true;

        if (!pClient->IsInGame() && V_stristr_fast(pCommandString, "say") != nullptr)
        {
            CCommand command{};
            if (!command.Tokenize(pCommandString))
                return false;

            const auto c = command.Arg(0);
            if (!c || c[0] == 0)
                return false;

            if (strncasecmp(c, "say", 3) == 0)
            {
                if (ms_log_chat->GetValue<bool>())
                    LOG("Blocked chat command from not-in-game client %s<%d>: %s",
                        pClient->GetName(), static_cast<int32_t>(pClient->GetSlot()), pCommandString);

                return true;
            }
        }

        return ExecuteStringCommand(pClient, pConCommand);
    }

    DeclareMemberDetourHook(IsHearingClient, bool, (CServerSideClient * pClient, int32_t nSlot))
    {
        if (pClient->GetSlot() == nSlot)
            return IsHearingClient(pClient, nSlot);

        if (nSlot < 0 || nSlot > 63)
            return false;

        // HACK 可能这里需要判nullptr?
        const auto pSource = sv->GetClient(static_cast<PlayerSlot_t>(nSlot));
        AssertPtr(pSource);

        auto       allow  = true;
        const auto action = forwards::OnClientCanHear->Invoke(pClient, pSource, &allow);
        if (action == EHookAction::Ignored)
            return IsHearingClient(pClient, nSlot);

        if (action == EHookAction::SkipCallReturnOverride)
            return allow;

        FatalError("OnClientCanHear: unsupported hook action '%s'", EHookActionName(action));
        return IsHearingClient(pClient, nSlot);
    }

    struct CmdKeyValuesRateState
    {
        const CServerSideClient* client         = nullptr;
        double                   lastRefillTime = -1.0;
        double                   tokens         = CmdKeyValues_BucketCapacity;
        int32_t                  logging        = 0;

        void Update(double now)
        {
            tokens = std::min(CmdKeyValues_BucketCapacity, tokens + (now - lastRefillTime) * CmdKeyValues_RefillRate);
        }

        [[nodiscard]] bool ShouldLog()
        {
            if (tokens < 1.0)
            {
                logging++;
                tokens = CmdKeyValues_BucketCapacity;
                return true;
            }

            return false;
        }

        [[nodiscard]] bool ShouldKick() const
        {
            return logging >= 3;
        }

    private:
        static constexpr double CmdKeyValues_BucketCapacity = 8.0;
        static constexpr double CmdKeyValues_RefillRate     = 2.0;
    };

    static CmdKeyValuesRateState s_CmdKeyValuesRateState[CS_MAX_PLAYERS];

    static void ResetCmdKeyValuesRateState(const PlayerSlot_t slot)
    {
        if (slot < CS_MAX_PLAYERS)
            s_CmdKeyValuesRateState[slot] = {};
    }

    DeclareMemberDetourHook(CLCMsg_CmdKeyValues, bool, (CServerSideClient * pClient, CNetMessage * pMessage))
    {
        if (!pClient || !pMessage)
            return false;

        const auto now   = Plat_FloatTime();
        auto&      state = s_CmdKeyValuesRateState[pClient->GetSlot()];
        if (state.client != pClient || state.lastRefillTime < 0.0 || now < state.lastRefillTime)
        {
            state        = {};
            state.client = pClient;
        }
        else
        {
            state.Update(now);
        }

        state.lastRefillTime = now;
        state.tokens -= 1.0;

        if (state.ShouldKick())
        {
            FLOG("Rejected CCLCMsg_CmdKeyValues from %s<%llu>: kicked", pClient->GetName(), pClient->GetSteamId());
            BanSteamIdInternal(pClient->GetSteamId(), 13);
            return false;
        }

        if (state.ShouldLog())
        {
            WARN("Rejected CCLCMsg_CmdKeyValues from %s<%llu>: dropped", pClient->GetName(), pClient->GetSteamId());
            return true;
        }

        return CLCMsg_CmdKeyValues(pClient, pMessage);
    }

    constexpr uint32_t max_message_rate             = 256;
    constexpr uint64_t max_decoded_bytes_per_second = 65536;
    constexpr uint64_t max_message_bytes            = 16384;
    constexpr uint32_t max_packet_offsets           = 64;
    constexpr uint32_t max_packets_per_second       = 1024;

    struct VoiceMessageSample
    {
        double   time            = 0.0;
        uint64_t decodedWorkSize = 0;
        uint32_t packetCount     = 0;
    };

    struct VoiceMessageRateState
    {
        VoiceMessageSample samples[max_message_rate]{};

        double   lastMessageTime = -1.0;
        double   lastLogTime     = -1.0;
        uint32_t firstMessage    = 0;
        uint32_t messageCount    = 0;
        uint64_t decodedWorkSize = 0;
        uint32_t packetCount     = 0;
    };

    static VoiceMessageRateState s_VoiceMessageRateState[CS_MAX_PLAYERS];

    static void ResetVoiceMessageRateState(const PlayerSlot_t slot)
    {
        const auto lastLogTime                    = s_VoiceMessageRateState[slot].lastLogTime;
        s_VoiceMessageRateState[slot]             = {};
        s_VoiceMessageRateState[slot].lastLogTime = lastLogTime;
    }

    static bool ShouldKick(const PlayerSlot_t slot, const double now, const uint64_t decodedWorkSize, const uint32_t packetCount)
    {
        auto& state = s_VoiceMessageRateState[slot];
        if (now < state.lastMessageTime)
            ResetVoiceMessageRateState(slot);
        state.lastMessageTime = now;

        while (state.messageCount != 0)
        {
            const auto& sample = state.samples[state.firstMessage];
            if (now - sample.time < 1.0)
                break;

            state.decodedWorkSize -= sample.decodedWorkSize;
            state.packetCount -= sample.packetCount;
            state.firstMessage = (state.firstMessage + 1) % max_message_rate;
            --state.messageCount;
        }

        if (state.messageCount >= max_message_rate)
            return true;
        if (decodedWorkSize > max_decoded_bytes_per_second - state.decodedWorkSize)
            return true;
        if (packetCount > max_packets_per_second - state.packetCount)
            return true;

        const auto index     = (state.firstMessage + state.messageCount) % max_message_rate;
        state.samples[index] = {now, decodedWorkSize, packetCount};
        ++state.messageCount;
        state.decodedWorkSize += decodedWorkSize;
        state.packetCount += packetCount;
        return false;
    }

    static void RejectVoiceMessage(const CServerSideClient* pClient, const double now)
    {
        if (ms_voice_lag_should_kick->GetValue<bool>())
            BanSteamIdInternal(pClient->GetSteamId(), 13);

        auto& state = s_VoiceMessageRateState[pClient->GetSlot()];
        if (state.lastLogTime < 0.0 || now < state.lastLogTime || now - state.lastLogTime >= 1.0)
        {
            state.lastLogTime = now;

            FLOG("Rejected CCLCMsg_VoiceData from %s<%llu>: (tracked_messages=%u tracked_work=%llu tracked_packets=%u)",
                 pClient->GetName(),
                 pClient->GetSteamId(),
                 state.messageCount,
                 state.decodedWorkSize,
                 state.packetCount);
        }
    }

    DeclareVirtualHook(CLCMsg_VoiceData, bool, (CServerSideClient * pClient, CNetMessage * pVoiceData))
    {
        if (!pClient || !pVoiceData || pClient->IsFakeClient())
            return false;

        const auto msg = static_cast<CCLCMsg_VoiceData*>(pVoiceData->AsProto());
        if (!msg || !msg->has_audio())
            return false;

        const auto xuid = msg->xuid();

        if (xuid == 0 || xuid != pClient->GetSteamId())
            return false;

        const auto& audio         = msg->audio();
        const auto  sectionNumber = audio.section_number();

        if (!VoiceDataFormat_t_IsValid(audio.format()))
            return false;

        const auto  now           = Plat_FloatTime();
        const auto  packetOffsets = static_cast<uint32_t>(audio.packet_offsets_size());
        const auto  numPackets    = audio.num_packets();
        const auto& voiceData     = audio.voice_data();
        const auto  voiceDataPtr  = voiceData.data();
        const auto  voiceDataSize = voiceData.size();

        if (voiceDataSize == 0 && (packetOffsets != 0 || numPackets != 0))
            return false;

        // Check cheap fields before ByteSizeLong walks the protobuf fields.
        if (packetOffsets > max_packet_offsets || numPackets > max_packet_offsets || voiceDataSize > max_message_bytes)
            return false;

        const auto messageSize = msg->ByteSizeLong();
        if (messageSize > max_message_bytes)
            return false;

        const auto packetCount     = std::max(packetOffsets, numPackets);
        const auto decodedWorkSize = static_cast<uint64_t>(messageSize) + static_cast<uint64_t>(packetCount) * sizeof(uint32_t);
        if (ShouldKick(pClient->GetSlot(), now, decodedWorkSize, packetCount))
        {
            RejectVoiceMessage(pClient, now);

            // kicked
            return ms_voice_lag_should_kick->GetValue<bool>() ? false : true;
        }

        const auto format         = audio.format();
        const auto hasVoiceLevel  = audio.has_voice_level();
        auto       voiceLevel     = audio.voice_level();
        const auto pPacketOffsets = packetOffsets != 0 ? audio.packet_offsets().data() : nullptr;

        const auto action = forwards::OnClientSpeakPre->Invoke(pClient, xuid, sectionNumber, voiceDataPtr, voiceDataSize, format, hasVoiceLevel, voiceLevel, pPacketOffsets, packetOffsets, numPackets);
        if (action == EHookAction::SkipCallReturnOverride)
        {
            forwards::OnClientSpeakPost->Invoke(pClient, xuid, sectionNumber, voiceDataPtr, voiceDataSize, format, hasVoiceLevel, voiceLevel, pPacketOffsets, packetOffsets, numPackets, action);
            return true;
        }

        if (action == EHookAction::Ignored)
        {
            if (format == VOICEDATA_FORMAT_OPUS && hasVoiceLevel)
            {
                if (!std::isfinite(voiceLevel))
                {
                    forwards::OnClientSpeakPost->Invoke(pClient, xuid, sectionNumber, voiceDataPtr, voiceDataSize, format, hasVoiceLevel, voiceLevel, pPacketOffsets, packetOffsets, numPackets, EHookAction::SkipCallReturnOverride);
                    return true;
                }

                if (voiceLevel > 0.0f)
                {
                    voiceLevel = 0.0f;
                    msg->mutable_audio()->set_voice_level(voiceLevel);
                }
            }

            const auto result = CLCMsg_VoiceData(pClient, pVoiceData);
            forwards::OnClientSpeakPost->Invoke(pClient, xuid, sectionNumber, voiceDataPtr, voiceDataSize, format, hasVoiceLevel, voiceLevel, pPacketOffsets, packetOffsets, numPackets, action);
            return result;
        }

        FatalError("OnClientSpeakPre: unsupported hook action '%s'", EHookActionName(action));
        return true;
    }

    DeclareVirtualHook(CLCMsg_RespondCvarValue, bool, (CServerSideClient * pClient, CNetMessage * pData))
    {
        const auto msg    = static_cast<const CCLCMsg_RespondCvarValue*>(pData->AsProto());
        const auto cookie = msg->cookie();

        if (cookie == 0)
            return true;

        const auto status = msg->status_code();
        const auto name   = msg->name().c_str();
        const auto value  = msg->value().c_str();

        forwards::OnClientQueryConVar->Invoke(pClient, cookie, status, name, value);

        return true;
    }

    DeclareMemberDetourHook(SendNetMessage, bool, (CServerSideClient * pClient, CNetMessage * pData, int8_t bufType))
    {
        if (const auto info = pData->GetNetMessage())
        {
            if (info->m_MessageId == NET_MESSAGE_ID_VOICE && ms_fix_voice_chat->GetValue<bool>()
                // ignore csharp proto
                && nullptr == dynamic_cast<CSharpNetworkDataWrapper*>(pData))
            {
                const auto msg   = pData->ToPB<CSVCMsg_VoiceData>();
                const auto slot  = pClient->GetSlot();
                const auto index = msg->entity();
                const auto xuid  = s_PlayerSeed[slot] + index - 1; // EntityIndex -> PlayerSlot
                msg->set_xuid(xuid);
            }
        }

        return SendNetMessage(pClient, pData, bufType);
    }
}

BeginStaticHookScope(HostSay)
{
    DeclareStaticDetourHook(HostSay, void, (CCSPlayerController * pFrom, const CCommand& args, bool bTeamOnly, uint32_t a4, const char* a5))
    {
        VPROF_MS_HOOK();

        if (!pFrom)
        {
            if (ms_log_chat->GetValue<bool>())
                LOG("Console %s -> %s", args.Arg(0), args.ArgS());

            if (forwards::OnConsoleSay->Invoke(args.ArgS()) != ECommandAction::Stopped)
                HostSay(pFrom, args, bTeamOnly, a4, a5);

            return;
        }

        const auto pClient = sv->GetClient(pFrom->GetPlayerSlot());
        if (pClient == nullptr)
        {
            WARN("pClient == nullptr");
            return;
        }

        const auto pCommand = args.Arg(0);
        const auto pArgs    = args.ArgS();

        AssertPtr(pCommand);
        AssertPtr(pArgs);

        std::string text(pArgs);

        // Y/U打字是会被引号包裹的
        // 但是空格的是没有的, 这里需要手动strip

        // Strip Quotes
        if (text.size() >= 2 && pArgs[0] == '"' && pArgs[text.size() - 1] == '"')
        {
            text.pop_back();
            text.erase(0, 1);
        }

        if (text.empty())
        {
            if (ms_log_chat->GetValue<bool>())
                LOG("Player %s -> %s -> EmptyString => [%s]", pClient->GetName(), pCommand, args.ArgS());

            return;
        }

        static auto starts_with_unicode = [](const std::string_view s) {
            const auto c = static_cast<uint8_t>(s[0]);
            // ASCII?
            if ((c & 0x80) == 0)
                return false;
            // Continuation byte?
            if ((c & 0xC0) == 0x80)
                return false;
            // Leading-byte patterns for 2–4 byte sequences
            return (c & 0xE0) == 0xC0     // 2-byte
                   || (c & 0xF0) == 0xE0  // 3-byte
                   || (c & 0xF8) == 0xF0; // 4-byte
        };

        if (!starts_with_unicode(text) && std::iscntrl(text[0]))
        {
            if (ms_log_chat->GetValue<bool>())
                LOG("Player %s -> %s -> control character => [%s]", pClient->GetName(), pCommand, args.ArgS());

            return;
        }

        if (ms_chat_block_whitespace->GetValue<bool>() && std::ranges::all_of(text, [](const char c) { return c == ' '; }))
        {
            // All Space
            if (ms_log_chat->GetValue<bool>())
                LOG("Player %s -> %s -> AllSpace", pClient->GetName(), pCommand);

            return;
        }

        const auto pArgument = text.c_str();

        if (ms_log_chat->GetValue<bool>())
            LOG("Player %s -> %s -> [%s] -> size=%d args=%d", pClient->GetName(), pCommand, pArgument, static_cast<int32_t>(text.size()), args.ArgC());

        const auto response = forwards::OnClientSayCommand->Invoke(pClient, bTeamOnly, pCommand, pArgument);
        if (response >= ECommandAction::Handled)
            return;

        HostSay(pFrom, args, bTeamOnly, a4, a5);
    }
}

BeginStaticHookScope(ScriptPrintMessageChatAll)
{
    DeclareStaticDetourHook(ScriptPrintMessageChatAll, void, (const char* pszMessage))
    {
        if (forwards::OnConsoleSay->Invoke(pszMessage) != ECommandAction::Stopped)
            ScriptPrintMessageChatAll(pszMessage);
    }
}

BeginStaticHookScope(ProcessClientSvcUserMessage)
{
    DeclareStaticDetourHook(ProcessClientSvcUserMessage, void, (int32_t nPlayerSlot, int32_t nMsgId, uint32_t nMsgSize, const void* pBuf))
    {
        ProcessClientSvcUserMessage(nPlayerSlot, nMsgId, nMsgSize, pBuf);

        if (nMsgId != CS_UM_CustomHudClicked || !pBuf || nMsgSize >= 0xFFFF || nPlayerSlot < 0 || nPlayerSlot >= CS_MAX_PLAYERS)
            return;

        CCSUsrMsg_CustomHudClicked message;
        if (!message.ParseFromArray(pBuf, static_cast<int32_t>(nMsgSize)))
            return;

        if (!message.has_custom_hud_layout() || !message.has_button_id())
            return;

        const auto packed = message.custom_hud_layout();
        const auto handle = CBaseHandle::FromPackedValue(packed);
        if (!handle.IsValid())
            return;

        static auto vtable = modules::server->GetVirtualTableByName("CCSCustomHudLayout");

        const auto pLayout = g_pGameEntitySystem->FindEntityByIndex<CCSCustomHudLayout*>(handle.GetEntryIndex());
        if (!pLayout || *reinterpret_cast<const uintptr_t*>(pLayout) != vtable || pLayout->GetActualEHandle().GetPackedValue() != packed)
            return;

        const auto pController = reinterpret_cast<CCSPlayerController*>(CCSPlayerController::FindBySlot(static_cast<PlayerSlot_t>(nPlayerSlot)));

        if (!pController || !pController->IsConnected())
            return;

        forwards::OnCustomHudLayoutClicked->Invoke(pController, pLayout, message.button_id().c_str());
    }
}

void InstallClientHooks()
{
    // NOTE 修改初始Seed以避免不同服务器的Seed相同, 再更换服务器后可能出现问题
    std::random_device rd;
    s_RandomSeed = (static_cast<uint64_t>(rd()) << 32) | rd();

    VHOOK(CSource2GameClients, CheckConnect, server);
    HOOK(CSource2GameClients, Connected);
    HOOK(CSource2GameClients, Disconnect);
    HOOK(CSource2GameClients, PutInServer);
    HOOK(CSource2GameClients, Active);
    VHOOK(CSource2GameClients, SettingsChanged, server);
    HOOK(CSource2GameClients, Command);
    HOOK(CSource2GameClients, FullyConnected);

    HOOK(CServerSideClient, ExecuteStringCommand);
    HOOK(CServerSideClient, CLCMsg_CmdKeyValues);
    HOOK(CServerSideClient, IsHearingClient);
    VHOOK(CServerSideClient, CLCMsg_VoiceData, engine);
    VHOOK(CServerSideClient, CLCMsg_RespondCvarValue, engine);
    HOOK(CServerSideClient, SendNetMessage);

    SHOOK(HostSay);
    SHOOK(ScriptPrintMessageChatAll);

    if (address::server::ProcessClientSvcUserMessage)
    {
        SHOOK(ProcessClientSvcUserMessage, {.address = reinterpret_cast<void*>(address::server::ProcessClientSvcUserMessage)});
    }
    else
    {
        FatalError("ProcessClientSvcUserMessage address unresolved.");
    }

    g_pHookManager->Hook_ClientFullyConnect(HookType_Post, [](PlayerSlot_t slot) {
        const auto pClient = sv->GetClient(slot);
        AssertPtr(pClient);
        pClient->ConsolePrint(MODSHARP_MESSAGE);
    });

    g_pHookManager->Hook_ClientConnect(HookType_Post, [](PlayerSlot_t slot, const char*, SteamId_t, bool) {
        if (slot >= CS_MAX_PLAYERS)
            return;
        CServerSideClient_Hooks::ResetVoiceMessageRateState(slot);
        CServerSideClient_Hooks::ResetCmdKeyValuesRateState(slot);
        s_PlayerSeed[slot] = s_RandomSeed;
        s_RandomSeed += 66;
    });

    g_pHookManager->Hook_ClientDisconnect(HookType_Post,
                                          [](PlayerSlot_t slot, int32_t, const char*, SteamId_t) {
                                              CServerSideClient_Hooks::ResetVoiceMessageRateState(slot);
                                              CServerSideClient_Hooks::ResetCmdKeyValuesRateState(slot);
                                              CCSPlayerController::ResetClanTagForSlot(slot);
                                          });

    ms_log_chat              = g_ConVarManager.CreateConVar("ms_log_chat", false, "Log chat messages.", FCVAR_RELEASE);
    ms_chat_block_whitespace = g_ConVarManager.CreateConVar("ms_chat_block_whitespace", true, "Block whitespace messages.", FCVAR_RELEASE);
    ms_fix_voice_chat        = g_ConVarManager.CreateConVar("ms_fix_voice_chat", true, "Fix voice chat.", FCVAR_RELEASE);
    ms_voice_lag_should_kick = g_ConVarManager.CreateConVar("ms_voice_lag_should_kick", false, "Whether to kick the player if attempt to lag the server is detected. True - kick, False - drop the packet", FCVAR_RELEASE);
}

void ExecuteClientStringCommand(CServerSideClient* pClient, const char* pCommandString)
{
    AssertPtr(pClient);
    AssertPtr(pCommandString);

    static auto net = g_pNetworkMessages->FindNetworkMessageByTypeName("CNETMsg_StringCmd");
    AssertPtr(net);
    auto msg = net->AllocateMessage()->ToPB<CNETMsg_StringCmd>();

    msg->set_command(pCommandString);

    CServerSideClient_Hooks::Detour_ExecuteStringCommand(pClient, msg);

    delete msg;
}

// What IEngineServer::ClientCommand does: a StringCmd sent to the client, default buffer.
void SendClientStringCommand(CServerSideClient* pClient, const char* pCommandString)
{
    AssertPtr(pClient);
    AssertPtr(pCommandString);

    const auto net = g_pNetworkMessages->FindNetworkMessagePartial("CNETMsg_StringCmd");
    AssertPtr(net);
    auto msg = net->AllocateMessage()->ToPB<CNETMsg_StringCmd>();

    msg->set_command(pCommandString);

    CServerSideClient_Hooks::Detour_SendNetMessage(pClient, msg, -1);

    g_pMemAlloc->Free(msg);
}
