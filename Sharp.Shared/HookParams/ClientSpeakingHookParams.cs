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

namespace Sharp.Shared.HookParams;

public interface IClientSpeakingHookParams : IFunctionParams, IClientFunctionParams
{
    /// <summary>
    ///     User steamid
    /// </summary>
    ulong Xuid { get; }

    /// <summary>
    ///     Voice section id
    /// </summary>
    uint SectionNumber { get; }

    /// <summary>
    ///     Voice data
    /// </summary>
    nint PVoiceData { get; }

    /// <summary>
    ///     Size of voice data
    /// </summary>
    int Size { get; }

    /// <summary>
    ///     The receiver only uses <see cref="VoiceLevel" /> for the Opus format
    /// </summary>
    VoiceDataFormat_t Format { get; }

    /// <summary>
    ///     False when the client did not send voice_level, in which case <see cref="VoiceLevel" /> is 0
    /// </summary>
    bool HasVoiceLevel { get; }

    /// <summary>
    ///     Level reported by the client (dB); a normal client goes no lower than -90. In Pre it is the original value.
    ///     In Post with Action Ignored it is the value actually forwarded (an Opus frame above 0 is clamped to 0); with
    ///     SkipCallReturnOverride it is the original value (a frame blocked in Pre, or an Opus frame dropped whole
    ///     because voice_level is not finite).
    /// </summary>
    float VoiceLevel { get; }

    /// <summary>
    ///     End offset (uint32) of each Opus packet within <see cref="PVoiceData" />, <see cref="PacketOffsetCount" /> in
    ///     total; 0 when there are none. Valid only inside the callback.
    /// </summary>
    nint PPacketOffsets { get; }

    /// <summary>
    ///     Number of elements in <see cref="PPacketOffsets" />; native already drops frames with more than 64
    /// </summary>
    uint PacketOffsetCount { get; }

    /// <summary>
    ///     The receiver drops the whole frame when this exceeds <see cref="PacketOffsetCount" />, exceeds 4, or is not
    ///     less than the voice data size; otherwise it plays only the first NumPackets packets
    /// </summary>
    uint NumPackets { get; }
}
