// Copyright 2022 The Forgotten Server Authors. All rights reserved.
// Use of this source code is governed by the GPL-2.0 License that can be found in the LICENSE file.

#include "otpch.h"

#include "party.h"
#include "game.h"
#include "chat.h"
#include "configmanager.h"
#include "events.h"
#include "scheduler.h"

#include <fmt/format.h>

extern Game g_game;
extern ConfigManager g_config;
extern Events* g_events;
extern Chat* g_chat;
extern Scheduler g_scheduler;

namespace {

// Every live party is registered here. All game logic (including scheduler callbacks) runs on the
// dispatcher thread, so no locking is needed; consistency is guaranteed by serialised execution plus
// the idempotent checks below (a stale scheduler event can never act on a different state).
std::unordered_map<uint32_t, Party*> partyByGuid;
std::unordered_set<Party*> allParties;

constexpr uint32_t POSITION_BROADCAST_INTERVAL = 1000;

std::string jsonEscape(const std::string& s)
{
	std::string out;
	out.reserve(s.size() + 2);
	for (char c : s) {
		switch (c) {
			case '"': out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n"; break;
			case '\r': out += "\\r"; break;
			case '\t': out += "\\t"; break;
			default:
				if (static_cast<unsigned char>(c) < 0x20) {
					out += ' ';
				} else {
					out += c;
				}
		}
	}
	return out;
}

const char* statusToString(SharedExpStatus_t status)
{
	switch (status) {
		case SHAREDEXP_OK: return "ok";
		case SHAREDEXP_TOOFARAWAY: return "far";
		case SHAREDEXP_LEVELDIFFTOOLARGE: return "level";
		case SHAREDEXP_INPROTECTIONZONE: return "pz";
		case SHAREDEXP_OFFLINE: return "offline";
		default: return "alone";
	}
}

const char* getSharedExpReturnMessage(SharedExpStatus_t value)
{
	switch (value) {
		case SHAREDEXP_OK:
			return "Shared Experience is now active.";
		case SHAREDEXP_TOOFARAWAY:
			return "Shared Experience has been activated, but some members of your party are too far away.";
		case SHAREDEXP_LEVELDIFFTOOLARGE:
			return "Shared Experience has been activated, but the level spread of your party is too wide.";
		case SHAREDEXP_INPROTECTIONZONE:
			return "Shared Experience has been activated, but some members of your party are in a protection zone.";
		case SHAREDEXP_OFFLINE:
			return "Shared Experience has been activated, but some members of your party are offline.";
		case SHAREDEXP_EMPTYPARTY:
			return "Shared Experience has been activated, but you are alone in your party.";
		default:
			return "An error occured. Unable to activate shared experience.";
	}
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Construction / registry
// ---------------------------------------------------------------------------------------------

Party::Party(Player* leader) : leaderGuid(leader->getGUID())
{
	PartyMember member;
	member.guid = leader->getGUID();
	member.name = leader->getName();
	member.player = leader;
	member.level = leader->getLevel();
	member.sharedStatus = SHAREDEXP_EMPTYPARTY;
	roster.push_back(std::move(member));

	partyByGuid[leaderGuid] = this;
	allParties.insert(this);

	leader->setParty(this);
	rebuildOnlineList();
}

Party::~Party()
{
	for (const PartyMember& member : roster) {
		auto it = partyByGuid.find(member.guid);
		if (it != partyByGuid.end() && it->second == this) {
			partyByGuid.erase(it);
		}
		if (member.disconnectEventId != 0) {
			g_scheduler.stopEvent(member.disconnectEventId);
		}
	}
	allParties.erase(this);
}

Party* Party::getByGuid(uint32_t guid)
{
	auto it = partyByGuid.find(guid);
	return it == partyByGuid.end() ? nullptr : it->second;
}

size_t Party::getMaxMembers()
{
	return static_cast<size_t>(std::max<int32_t>(2, g_config.getNumber(ConfigManager::PARTY_MAX_MEMBERS)));
}

PartyMember* Party::findMember(uint32_t guid)
{
	for (PartyMember& member : roster) {
		if (member.guid == guid) {
			return &member;
		}
	}
	return nullptr;
}

const PartyMember* Party::findMember(uint32_t guid) const
{
	for (const PartyMember& member : roster) {
		if (member.guid == guid) {
			return &member;
		}
	}
	return nullptr;
}

bool Party::isLeader(const Player* player) const
{
	return player && player->getGUID() == leaderGuid;
}

Player* Party::getLeader() const
{
	const PartyMember* member = findMember(leaderGuid);
	return member ? member->player : nullptr;
}

void Party::rebuildOnlineList()
{
	memberList.clear();
	for (const PartyMember& member : roster) {
		if (member.player && member.guid != leaderGuid) {
			memberList.push_back(member.player);
		}
	}
}

void Party::cancelDisconnectTimer(PartyMember& member)
{
	if (member.disconnectEventId != 0) {
		g_scheduler.stopEvent(member.disconnectEventId);
		member.disconnectEventId = 0;
	}
	member.disconnectedAt = 0;
}

// ---------------------------------------------------------------------------------------------
// Disband
// ---------------------------------------------------------------------------------------------

void Party::disband(bool force /*= false*/)
{
	if (disbanding) {
		return;
	}

	if (!g_events->eventPartyOnDisband(this) && !force && !roster.empty()) {
		return;
	}
	disbanding = true;

	// pending invitations
	PlayerVector invitees = std::move(inviteList);
	inviteList.clear();
	Player* currentLeader = getLeader();
	for (Player* invitee : invitees) {
		invitee->removePartyInvitation(this);
		invitee->sendCreatureShield(invitee);
		if (currentLeader) {
			currentLeader->sendCreatureShield(invitee);
		}
	}

	std::vector<PartyMember> members = std::move(roster);
	roster.clear();
	memberList.clear();

	PlayerVector online;
	for (PartyMember& member : members) {
		if (member.disconnectEventId != 0) {
			g_scheduler.stopEvent(member.disconnectEventId);
			member.disconnectEventId = 0;
		}

		auto it = partyByGuid.find(member.guid);
		if (it != partyByGuid.end() && it->second == this) {
			partyByGuid.erase(it);
		}

		if (Player* player = member.player) {
			player->setParty(nullptr);
			online.push_back(player);
		}
	}
	allParties.erase(this);

	g_chat->deletePartyChannel(this);

	for (Player* player : online) {
		player->sendClosePrivate(CHANNEL_PARTY);
		player->sendTextMessage(MESSAGE_INFO_DESCR, "Your party has been disbanded.");
		sendOpcode(player, "{\"action\":\"state\",\"data\":null}");
	}

	for (Player* player : online) {
		g_game.updatePlayerShield(player);
		for (Player* other : online) {
			other->sendCreatureSkull(player);
			other->sendCreatureShield(player);
		}
		g_game.updatePlayerHelpers(*player);
	}

	delete this;
}

// ---------------------------------------------------------------------------------------------
// Membership
// ---------------------------------------------------------------------------------------------

bool Party::leaveParty(Player* player)
{
	if (!player || !isMember(player->getGUID())) {
		return false;
	}

	if (player->getParty() == this && !g_events->eventPartyOnLeave(this, player)) {
		return false;
	}

	return removeMember(player->getGUID(), PARTY_LEAVE_VOLUNTARY);
}

bool Party::kickMember(Player* requester, uint32_t guid)
{
	// only the leader may remove others, and the leader cannot be kicked (he must leave/pass leadership)
	if (!requester || !isLeader(requester) || requester->getParty() != this) {
		return false;
	}

	if (guid == leaderGuid || !isMember(guid)) {
		return false;
	}

	return removeMember(guid, PARTY_LEAVE_KICKED);
}

void Party::electNewLeader()
{
	// prefer a connected member, otherwise keep the leadership inside the party for an offline one
	const PartyMember* chosen = nullptr;
	for (const PartyMember& member : roster) {
		if (member.player) {
			chosen = &member;
			break;
		}
	}
	if (!chosen && !roster.empty()) {
		chosen = &roster.front();
	}

	if (!chosen) {
		return;
	}

	leaderGuid = chosen->guid;
	rebuildOnlineList();

	broadcastPartyMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} is now the leader of the party.", chosen->name), true);
	if (chosen->player) {
		chosen->player->sendTextMessage(MESSAGE_INFO_DESCR, "You are now the leader of the party.");
	}
}

bool Party::removeMember(uint32_t guid, PartyLeaveReason_t reason)
{
	auto it = std::find_if(roster.begin(), roster.end(), [guid](const PartyMember& m) { return m.guid == guid; });
	if (it == roster.end()) {
		return false;
	}

	Player* removed = it->player;
	const std::string removedName = it->name;
	const bool wasLeader = (guid == leaderGuid);

	cancelDisconnectTimer(*it);
	roster.erase(it);

	auto reg = partyByGuid.find(guid);
	if (reg != partyByGuid.end() && reg->second == this) {
		partyByGuid.erase(reg);
	}

	if (removed) {
		removed->setParty(nullptr);
		removed->sendClosePrivate(CHANNEL_PARTY);
		g_game.updatePlayerShield(removed);
		g_game.updatePlayerHelpers(*removed);
		removed->sendCreatureSkull(removed);
		sendOpcode(removed, "{\"action\":\"state\",\"data\":null}");

		switch (reason) {
			case PARTY_LEAVE_KICKED:
				removed->sendTextMessage(MESSAGE_INFO_DESCR, "You have been removed from the party.");
				break;
			default:
				removed->sendTextMessage(MESSAGE_INFO_DESCR, "You have left the party.");
				break;
		}
	}

	if (roster.empty()) {
		// last member gone: the party ends
		disband(true);
		return true;
	}

	if (wasLeader) {
		electNewLeader();
	}
	rebuildOnlineList();

	for (const PartyMember& member : roster) {
		if (!member.player) {
			continue;
		}
		if (removed) {
			member.player->sendCreatureSkull(removed);
			removed->sendPlayerPartyIcons(member.player);
		}
		g_game.updatePlayerHelpers(*member.player);
	}

	switch (reason) {
		case PARTY_LEAVE_KICKED:
			broadcastPartyMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has been removed from the party.", removedName));
			break;
		case PARTY_LEAVE_DISCONNECT_TIMEOUT:
			broadcastPartyMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} was removed from the party after being disconnected for too long.", removedName));
			break;
		default:
			broadcastPartyMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has left the party.", removedName));
			break;
	}

	updateAllPartyIcons();
	refreshSharedExperience();
	broadcastState();
	broadcastPositions(true);
	return true;
}

bool Party::setLeaderByGuid(uint32_t guid)
{
	PartyMember* member = findMember(guid);
	if (!member || guid == leaderGuid) {
		return false;
	}

	Player* oldLeader = getLeader();
	leaderGuid = guid;
	rebuildOnlineList();

	broadcastPartyMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} is now the leader of the party.", member->name), true);

	for (const PartyMember& m : roster) {
		if (!m.player) {
			continue;
		}
		if (oldLeader) {
			m.player->sendCreatureShield(oldLeader);
		}
		if (member->player) {
			m.player->sendCreatureShield(member->player);
		}
	}

	for (Player* invitee : inviteList) {
		if (oldLeader) {
			invitee->sendCreatureShield(oldLeader);
		}
		if (member->player) {
			invitee->sendCreatureShield(member->player);
		}
	}

	if (member->player) {
		member->player->sendTextMessage(MESSAGE_INFO_DESCR, "You are now the leader of the party.");
	}

	refreshSharedExperience();
	updateAllPartyIcons();
	broadcastState();
	return true;
}

bool Party::passPartyLeadership(Player* player)
{
	if (!player || isLeader(player) || player->getParty() != this) {
		return false;
	}
	return setLeaderByGuid(player->getGUID());
}

bool Party::joinParty(Player& player)
{
	if (!g_events->eventPartyOnJoin(this, &player)) {
		return false;
	}

	auto it = std::find(inviteList.begin(), inviteList.end(), &player);
	if (it == inviteList.end()) {
		return false;
	}

	// a player can only be in ONE party and a slot can only exist once
	if (player.getParty() || isMember(player.getGUID())) {
		return false;
	}

	if (roster.size() >= getMaxMembers()) {
		player.sendTextMessage(MESSAGE_INFO_DESCR, "This party is full.");
		return false;
	}

	inviteList.erase(it);
	player.removePartyInvitation(this);

	broadcastPartyMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has joined the party.", player.getName()));

	PartyMember member;
	member.guid = player.getGUID();
	member.name = player.getName();
	member.player = &player;
	member.level = player.getLevel();
	roster.push_back(std::move(member));
	partyByGuid[player.getGUID()] = this;
	everHadMembers = true;

	player.setParty(this);
	rebuildOnlineList();

	g_game.updatePlayerShield(&player);
	updateAllPartyIcons();
	for (const PartyMember& m : roster) {
		if (m.player) {
			g_game.updatePlayerHelpers(*m.player);
		}
	}

	if (Player* leader = getLeader()) {
		const std::string& leaderName = leader->getName();
		player.sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("You have joined {:s}'{:s} party. Open the party channel to communicate with your companions.", leaderName, leaderName.back() == 's' ? "" : "s"));
	} else {
		player.sendTextMessage(MESSAGE_INFO_DESCR, "You have joined the party. Open the party channel to communicate with your companions.");
	}

	refreshSharedExperience();
	broadcastState();
	broadcastPositions(true);
	return true;
}

bool Party::removeInvite(Player& player, bool removeFromPlayer/* = true*/)
{
	auto it = std::find(inviteList.begin(), inviteList.end(), &player);
	if (it == inviteList.end()) {
		return false;
	}

	inviteList.erase(it);

	if (Player* leader = getLeader()) {
		leader->sendCreatureShield(&player);
	}
	player.sendCreatureShield(&player);
	if (Player* leader = getLeader()) {
		player.sendCreatureShield(leader);
	}

	if (removeFromPlayer) {
		player.removePartyInvitation(this);
	}

	// a party that never got a second member is just an unanswered invitation: drop it when the last one goes away
	if (!everHadMembers && roster.size() == 1 && inviteList.empty()) {
		disband(true);
		return true;
	}

	for (const PartyMember& m : roster) {
		if (m.player) {
			g_game.updatePlayerHelpers(*m.player);
		}
	}
	broadcastState();
	return true;
}

void Party::revokeInvitation(Player& player)
{
	Player* leader = getLeader();
	if (!leader) {
		return;
	}

	player.sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has revoked {:s} invitation.", leader->getName(), leader->getSex() == PLAYERSEX_FEMALE ? "her" : "his"));
	leader->sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("Invitation for {:s} has been revoked.", player.getName()));
	removeInvite(player);
}

bool Party::invitePlayer(Player& player)
{
	Player* leader = getLeader();
	if (!leader || isPlayerInvited(&player) || isMember(player.getGUID())) {
		return false;
	}

	if (roster.size() + inviteList.size() >= getMaxMembers()) {
		leader->sendTextMessage(MESSAGE_INFO_DESCR, "Your party is full.");
		return false;
	}

	if (roster.size() == 1 && inviteList.empty()) {
		leader->sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has been invited. Open the party channel to communicate with your members.", player.getName()));
		g_game.updatePlayerShield(leader);
		leader->sendCreatureSkull(leader);
	} else {
		leader->sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has been invited.", player.getName()));
	}

	inviteList.push_back(&player);

	for (const PartyMember& m : roster) {
		if (m.player) {
			g_game.updatePlayerHelpers(*m.player);
		}
	}

	leader->sendCreatureShield(&player);
	player.sendCreatureShield(leader);

	player.addPartyInvitation(this);

	player.sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} has invited you to {:s} party.", leader->getName(), leader->getSex() == PLAYERSEX_FEMALE ? "her" : "his"));
	broadcastState();
	return true;
}

bool Party::isPlayerInvited(const Player* player) const
{
	return std::find(inviteList.begin(), inviteList.end(), player) != inviteList.end();
}

// ---------------------------------------------------------------------------------------------
// Connection lifecycle
// ---------------------------------------------------------------------------------------------

void Party::onPlayerLogin(Player* player)
{
	if (!player || player->getParty()) {
		return;
	}

	if (Party* party = getByGuid(player->getGUID())) {
		party->onMemberLogin(player);
	}
}

void Party::onMemberLogin(Player* player)
{
	PartyMember* member = findMember(player->getGUID());
	if (!member) {
		return;
	}

	if (member->player == player) {
		return; // idempotent
	}

	const bool wasOffline = (member->player == nullptr);
	cancelDisconnectTimer(*member);
	member->player = player;
	member->level = player->getLevel();
	player->setParty(this);
	rebuildOnlineList();

	g_game.updatePlayerShield(player);
	updateAllPartyIcons();
	for (const PartyMember& m : roster) {
		if (m.player) {
			g_game.updatePlayerHelpers(*m.player);
		}
	}

	player->sendTextMessage(MESSAGE_INFO_DESCR, "You are still in your party.");
	if (wasOffline) {
		for (const PartyMember& m : roster) {
			if (m.player && m.player != player) {
				m.player->sendTextMessage(MESSAGE_INFO_DESCR, fmt::format("{:s} is back online.", player->getName()));
			}
		}
	}

	refreshSharedExperience();
	broadcastState();
	broadcastPositions(true);
}

void Party::onMemberLogout(Player* player)
{
	PartyMember* member = findMember(player->getGUID());
	if (!member || member->player != player) {
		return; // stale call (e.g. the slot was already re-attached to a newer session)
	}

	// never keep a pointer to a Player that is about to be destroyed
	member->player = nullptr;
	player->setParty(nullptr);
	member->disconnectedAt = OTSYS_TIME();

	const uint32_t guid = member->guid;
	const uint32_t grace = static_cast<uint32_t>(std::max<int32_t>(1000, g_config.getNumber(ConfigManager::PARTY_DISCONNECT_GRACE)));
	member->disconnectEventId = g_scheduler.addEvent(createSchedulerTask(grace, [guid]() { Party::onDisconnectTimeout(guid); }));

	rebuildOnlineList();

	for (const PartyMember& m : roster) {
		if (m.player) {
			g_game.updatePlayerHelpers(*m.player);
		}
	}

	refreshSharedExperience();
	broadcastState();
	broadcastPositions(true);
}

void Party::onDisconnectTimeout(uint32_t guid)
{
	Party* party = getByGuid(guid);
	if (!party) {
		return;
	}

	PartyMember* member = party->findMember(guid);
	if (!member || member->player) {
		return; // came back (timer is normally cancelled, this covers an already queued event)
	}

	member->disconnectEventId = 0;
	party->removeMember(guid, PARTY_LEAVE_DISCONNECT_TIMEOUT);
}

// ---------------------------------------------------------------------------------------------
// Messages / icons
// ---------------------------------------------------------------------------------------------

void Party::updateAllPartyIcons()
{
	for (const PartyMember& member : roster) {
		if (!member.player) {
			continue;
		}
		for (const PartyMember& other : roster) {
			if (other.player) {
				member.player->sendCreatureShield(other.player);
				member.player->sendCreatureSkull(other.player);
			}
		}
	}
}

void Party::broadcastPartyMessage(MessageClasses msgClass, const std::string& msg, bool sendToInvitations /*= false*/)
{
	for (const PartyMember& member : roster) {
		if (member.player) {
			member.player->sendTextMessage(msgClass, msg);
		}
	}

	if (sendToInvitations) {
		for (Player* invitee : inviteList) {
			invitee->sendTextMessage(msgClass, msg);
		}
	}
}

bool Party::canOpenCorpse(uint32_t ownerId) const
{
	if (Player* player = g_game.getPlayerByID(ownerId)) {
		return player->getParty() == this;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------
// Shared experience
//
// Party membership and shared-experience eligibility are deliberately independent. Eligibility is
// recomputed from the live state of every online member (position, PZ, level) and NEVER removes
// anybody from the party. Combat participation is no longer required.
// ---------------------------------------------------------------------------------------------

bool Party::refreshSharedExperience()
{
	// highest level among connected members (original balance rule: min level = 2/3 of the highest)
	uint32_t highestLevel = 0;
	for (const PartyMember& member : roster) {
		if (member.player) {
			highestLevel = std::max(highestLevel, member.player->getLevel());
		}
	}
	const uint32_t minLevel = static_cast<uint32_t>(std::ceil((static_cast<float>(highestLevel) * 2) / 3));

	std::vector<SharedExpStatus_t> newStatus(roster.size(), SHAREDEXP_OK);
	std::vector<size_t> candidates;
	for (size_t i = 0; i < roster.size(); ++i) {
		const Player* player = roster[i].player;
		if (!player) {
			newStatus[i] = SHAREDEXP_OFFLINE;
		} else if (player->getZone() == ZONE_PROTECTION) {
			newStatus[i] = SHAREDEXP_INPROTECTIONZONE;
		} else if (player->getLevel() < minLevel) {
			newStatus[i] = SHAREDEXP_LEVELDIFFTOOLARGE;
		} else {
			candidates.push_back(i);
		}
	}

	// distance: original range is measured against the leader. If the leader is not a candidate
	// (offline/PZ/level) or alone, use the candidate that has the most candidates around him.
	auto inRange = [this](size_t a, size_t b) {
		return Position::areInRange<EXPERIENCE_SHARE_RANGE, EXPERIENCE_SHARE_RANGE, EXPERIENCE_SHARE_FLOORS>(
			roster[a].player->getPosition(), roster[b].player->getPosition());
	};

	auto neighbours = [&](size_t a) {
		size_t count = 0;
		for (size_t b : candidates) {
			if (b != a && inRange(a, b)) {
				++count;
			}
		}
		return count;
	};

	size_t anchor = roster.size();
	size_t bestCount = 0;
	for (size_t c : candidates) {
		const size_t count = neighbours(c);
		const bool isLeader = roster[c].guid == leaderGuid;
		if (anchor == roster.size() || count > bestCount || (count == bestCount && isLeader)) {
			anchor = c;
			bestCount = count;
		}
	}

	for (size_t c : candidates) {
		if (anchor != roster.size() && c != anchor && !inRange(anchor, c)) {
			newStatus[c] = SHAREDEXP_TOOFARAWAY;
		}
	}

	size_t okCount = 0;
	bool changed = false;
	for (size_t i = 0; i < roster.size(); ++i) {
		if (newStatus[i] == SHAREDEXP_OK) {
			++okCount;
		}
		const uint32_t level = roster[i].player ? roster[i].player->getLevel() : roster[i].level;
		if (roster[i].sharedStatus != newStatus[i] || roster[i].level != level) {
			changed = true;
		}
		roster[i].sharedStatus = newStatus[i];
		roster[i].level = level;
	}

	const bool enabled = okCount >= 2;
	const bool enabledChanged = (enabled != sharedExpEnabled);
	sharedExpEnabled = enabled;

	if (changed || enabledChanged) {
		if (sharedExpActive) {
			updateAllPartyIcons();
		}
		broadcastState();
		return true;
	}
	return false;
}

void Party::updateSharedExperience()
{
	refreshSharedExperience();
}

std::vector<Player*> Party::getEligibleMembers() const
{
	std::vector<Player*> eligible;
	for (const PartyMember& member : roster) {
		if (member.player && member.sharedStatus == SHAREDEXP_OK) {
			eligible.push_back(member.player);
		}
	}
	return eligible;
}

bool Party::setSharedExperience(Player* player, bool sharedExpActive)
{
	if (!player || !isLeader(player) || player->getParty() != this) {
		return false;
	}

	if (this->sharedExpActive == sharedExpActive) {
		return true;
	}

	this->sharedExpActive = sharedExpActive;
	refreshSharedExperience();

	if (sharedExpActive) {
		SharedExpStatus_t status = SHAREDEXP_OK;
		if (roster.size() < 2) {
			status = SHAREDEXP_EMPTYPARTY;
		} else {
			for (const PartyMember& member : roster) {
				if (member.sharedStatus != SHAREDEXP_OK) {
					status = member.sharedStatus;
					break;
				}
			}
		}
		player->sendTextMessage(MESSAGE_INFO_DESCR, getSharedExpReturnMessage(status));
	} else {
		player->sendTextMessage(MESSAGE_INFO_DESCR, "Shared Experience has been deactivated.");
	}

	updateAllPartyIcons();
	broadcastState();
	return true;
}

bool Party::canShareExperience(const Player* player) const
{
	if (!sharedExpActive || !sharedExpEnabled || !player) {
		return false;
	}
	const PartyMember* member = findMember(player->getGUID());
	return member && member->player == player && member->sharedStatus == SHAREDEXP_OK;
}

SharedExpStatus_t Party::getMemberSharedExperienceStatus(const Player* player) const
{
	if (roster.size() < 2) {
		return SHAREDEXP_EMPTYPARTY;
	}

	const PartyMember* member = player ? findMember(player->getGUID()) : nullptr;
	return member ? member->sharedStatus : SHAREDEXP_OFFLINE;
}

bool Party::canUseSharedExperience(const Player* player) const
{
	return getMemberSharedExperienceStatus(player) == SHAREDEXP_OK;
}

Player* Party::getSharedExperienceRepresentative(const Player* attacker)
{
	if (!sharedExpActive) {
		return nullptr;
	}

	// make sure the decision is based on the current state of the world, not on the last step event
	refreshSharedExperience();

	if (!canShareExperience(attacker)) {
		return nullptr;
	}

	if (Player* leader = getLeader()) {
		if (canShareExperience(leader)) {
			return leader;
		}
	}

	for (const PartyMember& member : roster) {
		if (member.player && canShareExperience(member.player)) {
			return member.player;
		}
	}
	return nullptr;
}

void Party::shareExperience(uint64_t experience, Creature* source/* = nullptr*/)
{
	refreshSharedExperience();

	std::vector<Player*> eligible = getEligibleMembers();
	if (eligible.empty()) {
		return;
	}

	uint64_t shareExperience = experience;
	g_events->eventPartyOnShareExperience(this, shareExperience, eligible);

	// the vector holds each eligible player exactly once, so experience is never granted twice
	for (Player* member : eligible) {
		member->onGainSharedExperience(shareExperience, source);
	}
}

// ---------------------------------------------------------------------------------------------
// Client synchronisation (server is the single source of truth, the client only renders)
// ---------------------------------------------------------------------------------------------

void Party::sendOpcode(Player* player, const std::string& payload) const
{
	if (!player || player->getOperatingSystem() < CLIENTOS_OTCLIENT_LINUX) {
		return;
	}

	NetworkMessage msg;
	msg.addByte(0x32);
	msg.addByte(PARTY_EXTENDED_OPCODE);
	msg.addString(payload);
	player->sendNetworkMessage(msg);
}

std::string Party::buildStateJson() const
{
	const int64_t now = OTSYS_TIME();
	const int64_t grace = std::max<int32_t>(1000, g_config.getNumber(ConfigManager::PARTY_DISCONNECT_GRACE));

	std::string json = fmt::format("{{\"action\":\"state\",\"data\":{{\"max\":{:d},\"sharedActive\":{:s},\"sharedEnabled\":{:s},\"leader\":{:d},\"members\":[",
		getMaxMembers(), sharedExpActive ? "true" : "false", sharedExpEnabled ? "true" : "false", leaderGuid);

	bool first = true;
	for (const PartyMember& member : roster) {
		if (!first) {
			json += ',';
		}
		first = false;

		int64_t remaining = 0;
		if (!member.player && member.disconnectedAt != 0) {
			remaining = std::max<int64_t>(0, grace - (now - member.disconnectedAt));
		}

		json += fmt::format("{{\"id\":{:d},\"name\":\"{:s}\",\"level\":{:d},\"online\":{:s},\"status\":\"{:s}\",\"remaining\":{:d}}}",
			member.guid, jsonEscape(member.name), member.level, member.player ? "true" : "false",
			statusToString(member.player ? member.sharedStatus : SHAREDEXP_OFFLINE), remaining);
	}

	json += "],\"invites\":[";
	first = true;
	for (const Player* invitee : inviteList) {
		if (!first) {
			json += ',';
		}
		first = false;
		json += fmt::format("\"{:s}\"", jsonEscape(invitee->getName()));
	}
	json += "]}}";
	return json;
}

std::string Party::buildPositionsJson() const
{
	// only CONNECTED members are listed: an offline member has no marker (no stale positions)
	std::string json = "{\"action\":\"pos\",\"data\":[";
	bool first = true;
	for (const PartyMember& member : roster) {
		if (!member.player) {
			continue;
		}
		if (!first) {
			json += ',';
		}
		first = false;
		const Position& pos = member.player->getPosition();
		json += fmt::format("[{:d},{:d},{:d},{:d}]", member.guid, pos.x, pos.y, pos.z);
	}
	json += "]}";
	return json;
}

void Party::sendNoPartyState(Player* player)
{
	if (!player || player->getOperatingSystem() < CLIENTOS_OTCLIENT_LINUX) {
		return;
	}

	NetworkMessage msg;
	msg.addByte(0x32);
	msg.addByte(PARTY_EXTENDED_OPCODE);
	msg.addString("{\"action\":\"state\",\"data\":null}");
	player->sendNetworkMessage(msg);
}

void Party::sendStateTo(Player* player) const
{
	sendOpcode(player, buildStateJson());
}

void Party::broadcastState()
{
	if (roster.empty()) {
		return;
	}

	const std::string json = buildStateJson();
	for (const PartyMember& member : roster) {
		if (member.player) {
			sendOpcode(member.player, json);
		}
	}
}

void Party::broadcastPositions(bool force)
{
	const std::string json = buildPositionsJson();
	if (!force && json == lastPositionsJson) {
		return;
	}
	lastPositionsJson = json;

	for (const PartyMember& member : roster) {
		if (member.player) {
			sendOpcode(member.player, json);
		}
	}
}

void Party::startPositionBroadcast()
{
	g_scheduler.addEvent(createSchedulerTask(POSITION_BROADCAST_INTERVAL, &Party::tickPositions));
}

void Party::tickPositions()
{
	// copy: broadcasting never destroys parties, but be defensive against future changes
	std::vector<Party*> parties(allParties.begin(), allParties.end());
	for (Party* party : parties) {
		if (allParties.count(party)) {
			party->refreshSharedExperience(); // keeps PZ/distance state accurate even without movement events
			party->broadcastPositions(false);
		}
	}

	g_scheduler.addEvent(createSchedulerTask(POSITION_BROADCAST_INTERVAL, &Party::tickPositions));
}
