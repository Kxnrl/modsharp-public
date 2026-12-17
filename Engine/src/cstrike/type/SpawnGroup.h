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

#ifndef CSTRIKE_TYPE_SPAWNGROUP_H
#define CSTRIKE_TYPE_SPAWNGROUP_H

#include "definitions.h"

#include "cstrike/type/CUtlString.h"
#include "cstrike/type/matrix3x4.h"

enum ResourceManifestLoadPriority_t
{
    RESOURCE_MANIFEST_LOAD_PRIORITY_DEFAULT = -1,
    RESOURCE_MANIFEST_LOAD_PRIORITY_LOW     = 0,
    RESOURCE_MANIFEST_LOAD_PRIORITY_MEDIUM,
    RESOURCE_MANIFEST_LOAD_PRIORITY_HIGH,
    RESOURCE_MANIFEST_LOAD_PRIORITY_IMMEDIATE,

    RESOURCE_MANIFEST_LOAD_PRIORITY_COUNT,
};

enum ESpawnGroupUnloadOption
{
    kSGUO_None = 0,
    kSGUO_SaveEntities,
    kSGUO_MergedIntoOwner,
};
#define MAX_SPAWN_GROUP_WORLD_NAME_LENGTH 4096

class IWorld
{
public:
};

class IComputeWorldOriginCallback
{
public:
    virtual matrix3x4_t ComputeWorldOrigin(const char* pWorldName, SpawnGroup_t hSpawnGroup, IWorld* pWorld) = 0;
};

void SetIdentityMatrix(matrix3x4_t& matrix)
{
    memset(matrix.Base(), 0, sizeof(float) * 3 * 4);
    matrix[0][0] = 1.0;
    matrix[1][1] = 1.0;
    matrix[2][2] = 1.0;
}

struct SpawnGroupDesc_t
{
public:
    SpawnGroupDesc_t() :
        m_pWorldOffsetCallback(nullptr),
        m_hOwner(0),
        m_iPriorityLoader(-2),
        m_manifestLoadPriority(RESOURCE_MANIFEST_LOAD_PRIORITY_DEFAULT),
        m_flTimeoutInterval(0.0f),
        m_bCreateClientEntitiesOnLaterConnectingClients(false),
        m_bDontSpawnEntities(false),
        m_bBlockUntilLoaded(false),
        m_bLoadStreamingData(true),
        m_bCreateNewSceneWorld(false),
        m_bManualCompletion(false),
        m_bSetActivePostLoad(false),
        m_bUnk(true),
        m_bLevelTransition(false),
        m_bUnk2(false),
        m_bUnk3(false)
    {
        SetIdentityMatrix(m_vecWorldOffset);
    }

    CUtlString                     m_sWorldName;
    CUtlString                     m_sWorldMountName;
    CUtlString                     m_sEntityLumpName;
    CUtlString                     m_sEntityFilterName;
    CUtlString                     m_sDescriptiveName;
    CUtlString                     m_sParentNameFixup;
    CUtlString                     m_sLocalNameFixup;
    IComputeWorldOriginCallback*   m_pWorldOffsetCallback;
    matrix3x4a_t                   m_vecWorldOffset;
    CUtlString                     m_sWorldGroupName;
    CUtlString                     m_sSaveFileName;
    SpawnGroup_t                   m_hOwner;
    int                            m_iPriorityLoader;
    ResourceManifestLoadPriority_t m_manifestLoadPriority;
    float                          m_flTimeoutInterval;

    bool m_bCreateClientEntitiesOnLaterConnectingClients;
    bool m_bDontSpawnEntities;
    bool m_bBlockUntilLoaded;
    bool m_bLoadStreamingData;
    bool m_bCreateNewSceneWorld;
    bool m_bManualCompletion;
    bool m_bSetActivePostLoad;
    bool m_bUnk;
    bool m_bLevelTransition;
    bool m_bUnk2;
    bool m_bUnk3;
};

#endif