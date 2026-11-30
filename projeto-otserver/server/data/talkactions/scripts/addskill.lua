-- /addskill nome, skill, quantidade
-- Exemplos:
--   /addskill Lucas, sword, 10
--   /addskill Lucas, magic, 5
--   /addskill Lucas, level, 20
--   /addskill Lucas, club          (quantidade padrão = 1)

local MAX_AMOUNT = 1000

local skillAliases = {
	["fist"] = SKILL_FIST,
	["club"] = SKILL_CLUB,
	["sword"] = SKILL_SWORD,
	["axe"] = SKILL_AXE,
	["distance"] = SKILL_DISTANCE,
	["dist"] = SKILL_DISTANCE,
	["shielding"] = SKILL_SHIELD,
	["shield"] = SKILL_SHIELD,
}

local function trim(text)
	return (text:gsub("^%s+", ""):gsub("%s+$", ""))
end

function onSay(player, words, param)
	if not player:getGroup():getAccess() then
		return true
	end

	if player:getAccountType() < ACCOUNT_TYPE_GOD then
		return false
	end

	if param == "" then
		player:sendCancelMessage("Uso: /addskill nome, skill, quantidade")
		return false
	end

	local split = param:split(",")
	if #split < 2 then
		player:sendCancelMessage("Parametros insuficientes. Uso: /addskill nome, skill, quantidade")
		return false
	end

	local targetName = trim(split[1])
	local skillName = trim(split[2]):lower()
	local amount = 1

	if split[3] then
		amount = tonumber(trim(split[3]))
		if not amount or amount < 1 or amount ~= math.floor(amount) then
			player:sendCancelMessage("A quantidade precisa ser um numero inteiro maior que 0.")
			return false
		end
	end

	if amount > MAX_AMOUNT then
		player:sendCancelMessage("A quantidade maxima por comando e " .. MAX_AMOUNT .. ".")
		return false
	end

	local target = Player(targetName)
	if not target then
		player:sendCancelMessage("Jogador " .. targetName .. " nao encontrado ou offline.")
		return false
	end

	local label

	if skillName == "level" or skillName == "lvl" or skillName == "l" then
		local newLevel = target:getLevel() + amount
		target:addExperience(Game.getExperienceForLevel(newLevel) - target:getExperience(), false)
		label = "level"

	elseif skillName == "magic" or skillName == "ml" or skillName == "m" then
		local vocation = target:getVocation()
		for _ = 1, amount do
			local needed = vocation:getRequiredManaSpent(target:getBaseMagicLevel() + 1) - target:getManaSpent()
			target:addManaSpent(needed)
		end
		label = "magic level"

	else
		local skillId = skillAliases[skillName]
		if skillId == nil then
			player:sendCancelMessage("Skill invalida. Use: level, magic, fist, club, sword, axe, distance, shielding, fishing.")
			return false
		end

		local vocation = target:getVocation()
		for _ = 1, amount do
			local needed = vocation:getRequiredSkillTries(skillId, target:getSkillLevel(skillId) + 1) - target:getSkillTries(skillId)
			target:addSkillTries(skillId, needed)
		end
		label = skillName
	end

	player:sendTextMessage(MESSAGE_INFO_DESCR, string.format("Adicionado +%d de %s para %s.", amount, label, target:getName()))

	if target ~= player then
		target:sendTextMessage(MESSAGE_INFO_DESCR, string.format("Voce recebeu +%d de %s.", amount, label))
	end

	return false
end