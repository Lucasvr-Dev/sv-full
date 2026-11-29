// Copyright 2022 The Forgotten Server Authors. All rights reserved.
// Use of this source code is governed by the GPL-2.0 License that can be found in the LICENSE file.

#ifndef FS_PARTY_H_41D4D7CF417C4CC99FAE94D552255044
#define FS_PARTY_H_41D4D7CF417C4CC99FAE94D552255044

#include "player.h"
#include "monsters.h"

class Player;
class Party;

using PlayerVector = std::vector<Player*>;

static constexpr int32_t EXPERIENCE_SHARE_RANGE = 30;
static constexpr int32_t EXPERIENCE_SHARE_FLOORS = 1;

// Extended opcode (OTClient <-> server Lua) used by the party window / minimap markers.
static constexpr uint8_t PARTY_EXTENDED_OPCODE = 211;

// Why a member is (or is not) currently eligible to receive shared experience.
// Being ineligible NEVER removes the player from the party, it only means "no shared exp right now".
enum SharedExpStatus_t : uint8_t {
	SHAREDEXP_OK,
	SHAREDEXP_TOOFARAWAY,
	SHAREDEXP_LEVELDIFFTOOLARGE,
	SHAREDEXP_INPROTECTIONZONE,
	SHAREDEXP_OFFLINE,
	SHAREDEXP_EMPTYPARTY
};

enum PartyLeaveReason_t : uint8_t {
	PARTY_LEAVE_VOLUNTARY,
	PARTY_LEAVE_KICKED,
	PARTY_LEAVE_DISCONNECT_TIMEOUT
};

// A party slot. Members are identified by GUID (never by Player*), so the slot survives logout,
// relog, death and any other event that destroys/recreates the Player object.
struct PartyMember
{
	uint32_t guid = 0;
	std::string name;
	Player* player = nullptr; // nullptr while offline (never dereference without checking)
	uint32_t level = 0;
	int64_t disconnectedAt = 0;
	uint32_t disconnectEventId = 0; // scheduler event removing the member after the grace period
	SharedExpStatus_t sharedStatus = SHAREDEXP_OFFLINE;
};

class Party
{
	public:
		explicit Party(Player* leader);
		~Party();

		// non-copyable
		Party(const Party&) = delete;
		Party& operator=(const Party&) = delete;

		// ---- global (per-guid) lookup, used to re-attach players on login ----
		static Party* getByGuid(uint32_t guid);
		static void onPlayerLogin(Player* player);
		static void startPositionBroadcast();
		static void sendNoPartyState(Player* player);

		// ---- accessors ----
		// Online leader, or nullptr while the leader is disconnected (leadership is preserved by GUID).
		Player* getLeader() const;
		uint32_t getLeaderGuid() const {
			return leaderGuid;
		}
		// Online members, leader excluded.
		PlayerVector& getMembers() {
			return memberList;
		}
		const PlayerVector& getInvitees() const {
			return inviteList;
		}
		// Number of members (online or not), leader excluded.
		size_t getMemberCount() const {
			return roster.size() - 1;
		}
		size_t getRosterSize() const {
			return roster.size();
		}
		const std::vector<PartyMember>& getRoster() const {
			return roster;
		}
		size_t getInvitationCount() const {
			return inviteList.size();
		}
		bool isMember(uint32_t guid) const {
			return findMember(guid) != nullptr;
		}
		bool isLeader(const Player* player) const;
		bool empty() const {
			return roster.empty() && inviteList.empty();
		}
		static size_t getMaxMembers();

		// ---- membership ----
		void disband(bool force = false);
		bool invitePlayer(Player& player);
		bool joinParty(Player& player);
		void revokeInvitation(Player& player);
		bool removeInvite(Player& player, bool removeFromPlayer = true);
		bool isPlayerInvited(const Player* player) const;

		// leadership
		bool passPartyLeadership(Player* player);
		bool setLeaderByGuid(uint32_t guid);

		// removal
		bool leaveParty(Player* player);                       // voluntary
		bool kickMember(Player* requester, uint32_t guid);     // leader only

		// connection lifecycle (server authority)
		void onMemberLogin(Player* player);
		void onMemberLogout(Player* player);

		// ---- messages / icons ----
		void updateAllPartyIcons();
		void broadcastPartyMessage(MessageClasses msgClass, const std::string& msg, bool sendToInvitations = false);
		bool canOpenCorpse(uint32_t ownerId) const;

		// ---- shared experience ----
		void shareExperience(uint64_t experience, Creature* source = nullptr);
		bool setSharedExperience(Player* player, bool sharedExpActive);
		bool isSharedExperienceActive() const {
			return sharedExpActive;
		}
		bool isSharedExperienceEnabled() const {
			return sharedExpEnabled;
		}
		// true when sharing is active, enabled and this player currently meets all requirements
		bool canShareExperience(const Player* player) const;
		bool canUseSharedExperience(const Player* player) const;
		SharedExpStatus_t getMemberSharedExperienceStatus(const Player* player) const;
		// Player that receives (and then splits) the experience of `attacker`, nullptr if `attacker` is not eligible.
		Player* getSharedExperienceRepresentative(const Player* attacker);
		// Recalculate everybody's eligibility (position/PZ/level/connection). Notifies only on change.
		void updateSharedExperience();

		// ---- client sync ----
		void sendStateTo(Player* player) const;
		void broadcastState();
		void broadcastPositions(bool force);

	private:
		friend class Game;

		PartyMember* findMember(uint32_t guid);
		const PartyMember* findMember(uint32_t guid) const;
		void rebuildOnlineList();
		void electNewLeader();
		bool removeMember(uint32_t guid, PartyLeaveReason_t reason);
		void cancelDisconnectTimer(PartyMember& member);
		static void onDisconnectTimeout(uint32_t guid);
		static void tickPositions();
		bool refreshSharedExperience();
		std::vector<Player*> getEligibleMembers() const;
		std::string buildStateJson() const;
		std::string buildPositionsJson() const;
		void sendOpcode(Player* player, const std::string& payload) const;

		std::vector<PartyMember> roster;
		PlayerVector memberList; // online members except the leader (kept for API compatibility)
		PlayerVector inviteList;

		uint32_t leaderGuid = 0;
		std::string lastPositionsJson;

		bool sharedExpActive = false;
		bool sharedExpEnabled = false;
		bool everHadMembers = false;
		bool disbanding = false;
};

#endif
