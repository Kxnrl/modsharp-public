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

using Sharp.Shared.Enums;
using Sharp.Shared.Objects;

namespace Sharp.Shared.Listeners;

public interface IClientListener
{
    const int ApiVersion = 1;

    /// <summary>
    ///     Listenver version
    /// </summary>
    int ListenerVersion { get; }

    /// <summary>
    ///     Priority
    /// </summary>
    int ListenerPriority { get; }

    /// <summary>
    ///     Is allowed to check for Admin
    /// </summary>
    /// <returns>True = Block Check</returns>
    bool OnClientPreAdminCheck(IGameClient client)
        => false;

    /// <summary>
    ///     This session always gets a pair of <see cref="OnClientDisconnecting" /> and <see cref="OnClientDisconnected" />
    ///     when it disconnects, even if it has not finished joining (signon 2)
    /// </summary>
    /// <remarks>Two pairs in a row are possible when the engine forces the client to reconnect</remarks>
    void OnClientConnected(IGameClient client)
    {
    }

    void OnClientPutInServer(IGameClient client)
    {
    }

    void OnClientPostAdminCheck(IGameClient client)
    {
    }

    void OnClientDisconnecting(IGameClient client, NetworkDisconnectionReason reason)
    {
    }

    void OnClientDisconnected(IGameClient client, NetworkDisconnectionReason reason)
    {
    }

    /// <summary>
    ///     Called when a client changes a ConVar in <see cref="IGameClient.GetConVars" /> that has the
    ///     <see cref="ConVarFlags.UserInfo" /> flag set.
    /// </summary>
    /// <remarks>
    ///     <para>
    ///         This is commonly triggered when a player changes their name or other user info settings.
    ///     </para>
    ///     <para>
    ///         You can use this to validate or revert changes, such as enforcing name restrictions.
    ///     </para>
    /// </remarks>
    /// <param name="client">The client who changed the setting.</param>
    void OnClientSettingChanged(IGameClient client)
    {
    }

    /// <returns>
    ///     Both Handled and Stopped block this chat message; with multiple listeners, the largest value is used
    /// </returns>
    /// <remarks>
    ///     A message starting with the silent prefix (ChatCommand.TriggerPrefixes.Silent) is blocked
    ///     whatever is returned
    /// </remarks>
    ECommandAction OnClientSayCommand(IGameClient client, bool teamOnly, bool isCommand, string commandName, string message)
        => ECommandAction.Skipped;

    void OnAdminCacheReload()
    {
    }
}
