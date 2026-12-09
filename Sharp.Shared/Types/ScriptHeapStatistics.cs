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

namespace Sharp.Shared.Types;

public readonly record struct ScriptHeapStatistics
{
    public required ulong TotalHeapSize            { get; init; }
    public required ulong TotalHeapSizeExecutable  { get; init; }
    public required ulong TotalPhysicalSize        { get; init; }
    public required ulong TotalAvailableSize       { get; init; }
    public required ulong UsedHeapSize             { get; init; }
    public required ulong HeapSizeLimit            { get; init; }
    public required ulong MallocedMemory           { get; init; }
    public required ulong PeakMallocedMemory       { get; init; }
    public required ulong ExternalMemory           { get; init; }
    public required ulong TotalGlobalHandlesSize   { get; init; }
    public required ulong UsedGlobalHandlesSize    { get; init; }
    public required ulong NumberOfNativeContexts   { get; init; }
    public required ulong NumberOfDetachedContexts { get; init; }
}
