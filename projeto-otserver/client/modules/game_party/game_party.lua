-- Party window + minimap markers. Pure view layer: every action is sent to the server (opcode 211,
-- data/lib/core/party_system.lua -> C++ Party) which validates it; the UI only renders what the
-- server reports in the "state" and "pos" messages. Admin controls are shown only to the leader.
local OPCODE = 211

local window = nil
local button = nil
local state = nil            -- last "state" payload from the server (nil = not in a party)
local stateTime = 0          -- g_clock.millis() when `state` was received (for the disconnect countdown)
local markers = {}           -- [memberId] = minimap widget
local positions = {}         -- [memberId] = {x, y, z} (only connected members, as reported by the server)
local refreshEvent = nil

local STATUS_TEXT = {
    ok = {text = 'Sharing experience', color = '#6fd36f'},
    pz = {text = 'In protection zone', color = '#ffd35a'},
    far = {text = 'Too far away', color = '#ffd35a'},
    level = {text = 'Level spread too wide', color = '#ffd35a'},
    alone = {text = 'Waiting for members', color = '#BFBFBF'},
    offline = {text = 'Disconnected', color = '#ff6a6a'}
}

local function send(action, data)
    local protocol = g_game.getProtocolGame()
    if protocol then
        data = data or {}
        data.action = action
        protocol:sendExtendedOpcode(OPCODE, json.encode(data))
    end
end

local function getMinimap()
    if modules.game_minimap and modules.game_minimap.getMiniMapUi then
        local ok, minimap = pcall(modules.game_minimap.getMiniMapUi)
        if ok then
            return minimap
        end
    end
    return nil
end

local function selfMember()
    local player = g_game.getLocalPlayer()
    if not state or not player then
        return nil
    end
    local name = player:getName()
    for _, member in ipairs(state.members) do
        if member.name == name then
            return member
        end
    end
    return nil
end

local function isLeader()
    local me = selfMember()
    return me ~= nil and me.id == state.leader
end

-- ---------------------------------------------------------------------------------------------
-- Minimap markers
-- ---------------------------------------------------------------------------------------------

local function destroyMarker(id)
    local marker = markers[id]
    if marker then
        if not marker:isDestroyed() then
            marker:destroy()
        end
        markers[id] = nil
    end
end

local function clearMarkers()
    for id in pairs(markers) do
        destroyMarker(id)
    end
    positions = {}
end

local function memberById(id)
    if not state then
        return nil
    end
    for _, member in ipairs(state.members) do
        if member.id == id then
            return member
        end
    end
    return nil
end

local function refreshMarkers()
    local minimap = getMinimap()
    local me = selfMember()
    if not minimap or not state then
        return
    end

    local cameraZ = minimap:getCameraPosition().z

    for id in pairs(markers) do
        local member = memberById(id)
        -- only connected members have a marker; nothing stale is ever kept on screen
        if not member or not member.online or not positions[id] then
            destroyMarker(id)
        end
    end

    for id, pos in pairs(positions) do
        local member = memberById(id)
        if member and member.online and not (me and me.id == id) then
            local marker = markers[id]
            if marker and marker:isDestroyed() then
                marker = nil
                markers[id] = nil
            end
            if not marker then
                marker = g_ui.createWidget('MinimapFlag')
                marker:setPhantom(false)
                marker.onMouseRelease = function() return true end -- markers are informative only
                minimap:insertChild(1, marker)
                markers[id] = marker
            end

            local isLead = (id == state.leader)
            marker:setIcon(isLead and '/game_party/images/leader' or '/game_party/images/member')
            marker:setTooltip(string.format('%s%s (%d)', isLead and '[Leader] ' or '', member.name, member.level))

            if pos.z == cameraZ then
                marker:show()
                minimap:centerInPosition(marker, pos)
            else
                marker:hide()
            end
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- Window
-- ---------------------------------------------------------------------------------------------

local function statusFor(member)
    if not member.online then
        local remaining = math.max(0, math.ceil(((member.remaining or 0) - (g_clock.millis() - stateTime)) / 1000))
        return string.format('%s (%ds)', tr('Disconnected'), remaining), STATUS_TEXT.offline.color
    end
    local info = STATUS_TEXT[member.status] or STATUS_TEXT.alone
    return tr(info.text), info.color
end

local function refreshWindow()
    if not window then
        return
    end

    local list = window:getChildById('memberList')
    list:destroyChildren()

    local summary = window:getChildById('summary')
    local sharedInfo = window:getChildById('sharedInfo')
    local sharedButton = window:recursiveGetChildById('sharedButton')
    local leaveButton = window:recursiveGetChildById('leaveButton')
    local invitePanel = window:getChildById('invitePanel')
    local invitesLabel = window:getChildById('invitesLabel')

    if not state then
        summary:setText(tr('You are not in a party.'))
        sharedInfo:setText(tr('Invite a player (right click on him or type his name below) to create one.'))
        invitesLabel:setText('')
        sharedButton:hide()
        leaveButton:hide()
        invitePanel:show()
        return
    end

    local leader = isLeader()
    summary:setText(string.format('%s: %d / %d', tr('Members'), #state.members, state.max))
    sharedInfo:setText(tr('Shared Experience') .. ': ' ..
        (state.sharedActive and (state.sharedEnabled and tr('active') or tr('on, waiting for eligible members')) or tr('off')))

    for _, member in ipairs(state.members) do
        local row = g_ui.createWidget('PartyMemberRow', list)
        local isLead = member.id == state.leader
        row:getChildById('name'):setText((isLead and '* ' or '') .. member.name)
        row:getChildById('name'):setColor(isLead and '#ffd35a' or (member.online and '#ffffff' or '#8a8a8a'))
        row:getChildById('level'):setText(tostring(member.level))
        local text, color = statusFor(member)
        row:getChildById('status'):setText(text)
        row:getChildById('status'):setColor(color)

        local me = selfMember()
        local canManage = (leader and me ~= nil and member.id ~= me.id) and true or false
        local leaderButton = row:getChildById('leaderButton')
        local kickButton = row:getChildById('kickButton')
        -- administrative controls only exist for the leader (the server re-checks every request anyway)
        leaderButton:setVisible(canManage and member.online == true)
        kickButton:setVisible(canManage)
        local memberId = member.id
        leaderButton.onClick = function() send('leader', {id = memberId}) end
        kickButton.onClick = function() send('kick', {id = memberId}) end
        row:setTooltip(isLead and tr('Party leader') or '')
    end

    local invites = state.invites or {}
    if #invites > 0 then
        invitesLabel:setText(tr('Pending invitations') .. ': ' .. table.concat(invites, ', '))
    else
        invitesLabel:setText('')
    end

    invitePanel:setVisible(leader)
    sharedButton:setVisible(leader)
    sharedButton:setText(state.sharedActive and tr('Disable Shared Experience') or tr('Enable Shared Experience'))
    leaveButton:show()
end

local function onState(data)
    state = data
    stateTime = g_clock.millis()
    if not state then
        clearMarkers()
    end
    refreshWindow()
    refreshMarkers()
end

local function onPositions(data)
    positions = {}
    for _, entry in ipairs(data or {}) do
        positions[entry[1]] = {x = entry[2], y = entry[3], z = entry[4]}
    end
    refreshMarkers()
end

function onExtendedOpcode(protocol, opcode, buffer)
    local ok, msg = pcall(json.decode, buffer)
    if not ok or type(msg) ~= 'table' then
        return
    end
    if msg.action == 'state' then
        onState(msg.data)
    elseif msg.action == 'pos' then
        onPositions(msg.data)
    end
end

-- ---------------------------------------------------------------------------------------------
-- Actions
-- ---------------------------------------------------------------------------------------------

function invite()
    local edit = window:getChildById('invitePanel'):getChildById('inviteName')
    local name = edit:getText():trim()
    if #name > 0 then
        send('invite', {name = name})
        edit:setText('')
    end
end

function leave()
    send('leave')
end

function toggleShared()
    if state then
        send('share', {active = not state.sharedActive})
    end
end

function show()
    if not window then
        return
    end
    window:show()
    window:raise()
    window:focus()
    button:setOn(true)
    send('state')
end

function hide()
    if not window then
        return
    end
    window:hide()
    button:setOn(false)
end

function toggle()
    if window and window:isVisible() then
        hide()
    else
        show()
    end
end

-- 1s tick: disconnect countdown in the window + marker visibility on floor changes
local function tick()
    if state then
        if window and window:isVisible() then
            refreshWindow()
        end
        refreshMarkers()
    end
end

function online()
    if window then
        return
    end
    window = g_ui.displayUI('game_party')
    window:hide()
    button = modules.client_topmenu.addRightGameToggleButton('partyButton', tr('Party'),
        '/images/topbuttons/battle', toggle, false)
    button:setOn(false)
    state = nil
    refreshWindow()
    refreshEvent = cycleEvent(tick, 1000)
    send('state')
end

function offline()
    if refreshEvent then
        removeEvent(refreshEvent)
        refreshEvent = nil
    end
    clearMarkers()
    state = nil
    if button then
        button:destroy()
        button = nil
    end
    if window then
        window:destroy()
        window = nil
    end
end

function init()
    connect(g_game, {onGameStart = online, onGameEnd = offline})
    ProtocolGame.registerExtendedOpcode(OPCODE, onExtendedOpcode)
    if g_game.isOnline() then
        online()
    end
end

function terminate()
    disconnect(g_game, {onGameStart = online, onGameEnd = offline})
    ProtocolGame.unregisterExtendedOpcode(OPCODE, onExtendedOpcode)
    offline()
end