-- Party window <-> server bridge (extended opcode).
-- The server (C++ Party class) is the single authority: this file only relays requests from the client
-- to the validated Game::player* entry points; leader/membership rules are re-checked in C++.
PartySystem = {
	OPCODE = 211,
}

function PartySystem.onOpcode(player, buffer)
	local ok, req = pcall(json.decode, buffer)
	if not ok or type(req) ~= "table" then
		return
	end

	local action = req.action
	if action == "state" then
		player:partySendState()
	elseif action == "invite" and type(req.name) == "string" and #req.name > 0 and #req.name <= 40 then
		player:partyInvite(req.name)
	elseif action == "kick" and tonumber(req.id) then
		player:partyKick(tonumber(req.id))
	elseif action == "leader" and tonumber(req.id) then
		player:partyPassLeadership(tonumber(req.id))
	elseif action == "leave" then
		player:partyLeave()
	elseif action == "share" then
		player:partyShareExperience(req.active and true or false)
	end
end
