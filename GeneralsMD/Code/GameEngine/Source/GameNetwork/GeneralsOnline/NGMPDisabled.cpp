// GeneralsX @build dhaap 26/12/2026 Builds without NGMP (SAGE_USE_NGMP=OFF) but with the GameSpy menus: three of those
// menus (WOLLobbyMenu, WOLGameSetupMenu, WOLMapSelectMenu) call the online service directly. There is no session here:
// TheNGMPGame stays null, every service interface is null, and nothing connects to anything.
#include "PreRTS.h"

#ifndef SAGE_USE_NGMP

#include "GameNetwork/GeneralsOnline/OnlineServices_Manager.h"
#include "GameNetwork/GeneralsOnline/NGMP_interfaces.h"
#include "GameNetwork/GeneralsOnline/NGMPGame.h"
#include "GameNetwork/GeneralsOnline/NetworkMesh.h"
#include "GameNetwork/GeneralsOnline/NGMPWebSocket.h"

NGMPGame *TheNGMPGame = nullptr;

NGMP::NGMPWebSocket::~NGMPWebSocket() = default;
void NetworkMesh::Disconnect() {}
void NetworkMesh::StopLoadingKeepalive() {}
NGMP_OnlineServicesManager::NGMP_OnlineServicesManager() = default;
NGMP_OnlineServicesManager::~NGMP_OnlineServicesManager() = default;

NGMP_OnlineServicesManager &NGMP_OnlineServicesManager::getInstance()
{
	static NGMP_OnlineServicesManager instance;
	return instance;
}

NGMPGameSlot *NGMPGame::getGameSpySlot(Int) { return nullptr; }
void NGMP_OnlineServices_LobbyInterface::LeaveCurrentLobby() {}
void NGMP_OnlineServices_LobbyInterface::UpdateCurrentLobby_Map(AsciiString, AsciiString, bool, int) {}
void NGMP_OnlineServices_RoomsInterface::SendChatMessageToCurrentRoom(UnicodeString &, bool) {}
void WebSocket::SendData_ChangeName(UnicodeString &) {}

#endif
