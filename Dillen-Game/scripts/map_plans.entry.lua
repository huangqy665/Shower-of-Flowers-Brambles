local function iconPalette(tools)
    local options, names = script.list(), {}
    for _, tool in ipairs(tools) do
        if tool.source_key == "tool_icons" then
            for index, option in ipairs(tool.options) do
                local offset = index - 1
                options[index] = {
                    id = index, key = option.name, graphic = option.type, sprite = tool.icon, frame = index,
                    left = 330 - (math.floor(offset / 7) + 1) * 33, top = offset % 7 * 33
                }
                names[option.type] = option.name
            end
        end
    end
    return options, names
end

local function projectIcons(frame, state, chosen)
    local options, names = iconPalette(frame.tools)
    local option = options[frame.option]
    local shown = {}
    for _, plan in ipairs(state.visible) do shown[plan.id] = true end
    local active = chosen and chosen.id or 0
    state.editing = frame.open and frame.command and not frame.deploying and not frame.tactical
        and frame.mode ~= "weather" and frame.edit == "none" and shown[active] == true and option ~= nil
    state.placing = state.editing and frame.tool == "icons"
    state.options = state.placing and options or script.list()
    state.tool_y = state.placing and 99 or 0
    state.option_x = option and option.left or 0
    state.option_y = option and option.top or 0
    state.option_key = option and option.key or ""
    state.icons, state.placement, state.retained = script.list(), script.list(), script.list()
    state.capacity = #frame.objects + 1
    state.insert, state.hit, state.can_erase, state.selected_key = 0, 0, false, ""
    if state.placing and frame.pick > 0 then
        state.insert = frame.object_serial + 1
        state.placement[1] = { uid = state.insert, plan = active, source_id = frame.pick, graphic = option.graphic }
    end
    local hasIcons, nextHit = false, false
    for _, item in ipairs(frame.objects) do
        local own = item.plan == active
        local selected = state.editing and own and item.uid == frame.object
        if shown[item.plan] and names[item.graphic] then
            state.icons[#state.icons + 1] = {
                graphic_type = "mapinfo", graphic = item.graphic, anchor = "map.bp." .. item.uid,
                order = selected and 2147483647 or 2147483646,
                cells = { { cell = item.source_id, scale_milli = selected and 625 or 500 } }
            }
            if selected then
                state.can_erase, state.selected_key = true, names[item.graphic]
            end
            if own and state.editing then
                hasIcons = true
                if item.source_id == frame.province then
                    if state.hit == 0 or nextHit then state.hit = item.uid end
                    nextHit = selected
                end
            end
        end
        if not selected and not (own and frame.edit == "remove") then
            state.retained[#state.retained + 1] = {
                uid = item.uid, plan = item.plan, source_id = item.source_id, graphic = item.graphic
            }
        end
    end
    state.selecting = hasIcons and frame.tool == "select"
end

local function planBook(frame)
    local rows, visible, pending = script.list(), script.list(), script.list()
    local drawing = frame.show or frame.open
    local chosen
    for _, plan in ipairs(frame.book) do
        if plan.owner == frame.player then
            rows[#rows + 1] = {
                id = plan.id, title = plan.title, selection_frame = 1,
                visibility_frame = plan.visible and 1 or 2, share_frame = plan.shared and 1 or 2,
                next_visible = not plan.visible, next_shared = not plan.shared
            }
            if drawing and plan.visible then
                visible[#visible + 1] = { id = plan.id, title = plan.title, shared = plan.shared }
            end
            if plan.id == frame.selected or (not chosen and frame.edit == "none") then chosen = plan end
        end
    end
    if chosen then
        for _, row in ipairs(rows) do
            row.keep_object = row.id == chosen.id and 0 or frame.object
            if row.id == chosen.id then row.selection_frame = 2 end
        end
    end
    if frame.edit == "rename" and chosen and frame.draft ~= "" then
        pending[1] = {
            id = chosen.id, owner = chosen.owner, title = frame.draft, visible = chosen.visible, shared = chosen.shared
        }
    elseif frame.edit == "none" then
        pending[1] = { id = frame.serial + 1, owner = frame.player, title = "", visible = true, shared = false }
    end
    local state = {
        rows = rows, visible = visible, pending = pending, drawing = drawing, visible_count = #visible,
        selected = chosen and chosen.id or 0, title = chosen and chosen.title or "",
        writable = chosen ~= nil, target = pending[1] and pending[1].id or 0
    }
    projectIcons(frame, state, chosen)
    return state
end

return { map_plan_book = planBook }
