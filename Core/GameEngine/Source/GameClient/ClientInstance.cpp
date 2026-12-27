/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#include "PreRTS.h"
#include "GameClient/ClientInstance.h"

#define GENERALS_GUID "685EAFF2-3216-4265-B047-251C5F4B82F3"

namespace rts
{
HANDLE ClientInstance::s_mutexHandle = nullptr;
UnsignedInt ClientInstance::s_instanceIndex = 0;

#if defined(RTS_MULTI_INSTANCE)
Bool ClientInstance::s_isMultiInstance = true;
#else
Bool ClientInstance::s_isMultiInstance = false;
#endif

// GeneralsX @feature dhaap 09/12/2026 GX_INSTANCE_ID=<n> forces the client instance id (Options_Instance<n>.ini).
// The POSIX CreateMutex stub cannot detect other running instances, and the SDL3 entry point never calls
// ClientInstance::initialize() (only DEBUG_LOGGING builds do), so the override is applied from every accessor and
// wins over "-replay" (skipPrimaryInstance). Used by scripts/tooling/side_by_side.sh. Unset = unchanged behaviour.
static int forcedInstanceId()
{
	static int s_forced = -1;
	if (s_forced < 0)
	{
		const char *env = getenv("GX_INSTANCE_ID");
		s_forced = (env != nullptr && atoi(env) >= 1) ? atoi(env) : 0;
	}
	return s_forced;
}

static void applyForcedInstanceId(UnsignedInt &index, Bool &multi)
{
	if (const int id = forcedInstanceId())
	{
		index = static_cast<UnsignedInt>(id - 1);
		multi = (id > 1);
	}
}

bool ClientInstance::initialize()
{
	if (isInitialized())
	{
		return true;
	}

	applyForcedInstanceId(s_instanceIndex, s_isMultiInstance);

	// Create a mutex with a unique name to Generals in order to determine if our app is already running.
	// WARNING: DO NOT use this number for any other application except Generals.
	while (true)
	{
		if (isMultiInstance())
		{
			std::string guidStr = getFirstInstanceName();
			if (s_instanceIndex > 0u)
			{
				char idStr[33];
				itoa(s_instanceIndex, idStr, 10);
				guidStr.push_back('-');
				guidStr.append(idStr);
			}
			s_mutexHandle = CreateMutex(nullptr, FALSE, guidStr.c_str());
			if (GetLastError() == ERROR_ALREADY_EXISTS)
			{
				if (s_mutexHandle != nullptr)
				{
					CloseHandle(s_mutexHandle);
					s_mutexHandle = nullptr;
				}
				// Try again with a new instance.
				++s_instanceIndex;
				continue;
			}
		}
		else
		{
			s_mutexHandle = CreateMutex(nullptr, FALSE, getFirstInstanceName());
			if (GetLastError() == ERROR_ALREADY_EXISTS)
			{
				if (s_mutexHandle != nullptr)
				{
					CloseHandle(s_mutexHandle);
					s_mutexHandle = nullptr;
				}
				return false;
			}
		}
		break;
	}

	return true;
}

bool ClientInstance::isInitialized()
{
	return s_mutexHandle != nullptr;
}

bool ClientInstance::isMultiInstance()
{
	applyForcedInstanceId(s_instanceIndex, s_isMultiInstance);
	return s_isMultiInstance;
}

void ClientInstance::setMultiInstance(bool v)
{
	if (forcedInstanceId() > 0)
		return; // GeneralsX @feature dhaap 09/12/2026 GX_INSTANCE_ID wins
	if (isInitialized())
	{
		DEBUG_CRASH(("ClientInstance::setMultiInstance(%d) - cannot set multi instance after initialization", (int)v));
		return;
	}
	s_isMultiInstance = v;
}

void ClientInstance::skipPrimaryInstance()
{
	if (forcedInstanceId() > 0)
		return; // GeneralsX @feature dhaap 09/12/2026 GX_INSTANCE_ID wins
	if (isInitialized())
	{
		DEBUG_CRASH(("ClientInstance::skipPrimaryInstance() - cannot skip primary instance after initialization"));
		return;
	}
	s_instanceIndex = 1;
}

UnsignedInt ClientInstance::getInstanceIndex()
{
	applyForcedInstanceId(s_instanceIndex, s_isMultiInstance);
	DEBUG_ASSERTLOG(isInitialized(), ("ClientInstance::isInitialized() failed"));
	return s_instanceIndex;
}

UnsignedInt ClientInstance::getInstanceId()
{
	return getInstanceIndex() + 1;
}

const char* ClientInstance::getFirstInstanceName()
{
	return GENERALS_GUID;
}

} // namespace rts
