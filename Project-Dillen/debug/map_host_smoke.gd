extends SceneTree

var started := Time.get_ticks_msec()
var running := false

func _initialize():
    change_scene_to_file("res://Main.tscn")

func _process(_delta):
    if Time.get_ticks_msec() - started > 300000:
        push_error("Map host smoke timed out")
        quit(1)
    if not running and current_scene and current_scene.get_meta("dillen_ready", false) and root.get_camera_3d():
        running = true
        exercise()
    return false

func presented():
    while current_scene.get_meta("dillen_completed", 0) < current_scene.get_meta("dillen_submitted", 0) or current_scene.get_meta("dillen_picking", false):
        await process_frame

func mouse_button(position: Vector2, index: MouseButton, pressed: bool, ctrl: bool = false):
    var event := InputEventMouseButton.new()
    event.button_index = index
    event.pressed = pressed
    event.ctrl_pressed = ctrl
    event.position = position
    event.global_position = position
    root.push_input(event, true)

func hover(position: Vector2):
    var motion := InputEventMouseMotion.new()
    motion.position = position
    motion.global_position = position
    root.push_input(motion, true)

func click(position: Vector2):
    mouse_button(position, MOUSE_BUTTON_LEFT, true)
    mouse_button(position, MOUSE_BUTTON_LEFT, false)

func click_and_present(position: Vector2):
    click(position)
    await presented()
    await process_frame

func drag(position: Vector2, relative: Vector2, button: MouseButton, mask: MouseButtonMask):
    mouse_button(position, button, true)
    var motion := InputEventMouseMotion.new()
    motion.position = position + relative
    motion.global_position = motion.position
    motion.relative = relative
    motion.button_mask = mask
    root.push_input(motion, true)
    mouse_button(motion.position, button, false)

func capture(stage: String) -> Image:
    await RenderingServer.frame_post_draw
    var path := OS.get_environment("DILLEN_PROBE_OUTPUT")
    var image := root.get_texture().get_image()
    if image.is_empty() or (not path.is_empty() and image.save_png(path.path_join(stage + ".png")) != OK):
        push_error("Map host screenshot failed")
        quit(1)
    return image

func changed(first: Image, second: Image, area: Rect2i) -> float:
    var count := 0
    var total := 0
    for row in range(area.position.y, area.end.y, 5):
        for column in range(area.position.x, area.end.x, 5):
            var delta := first.get_pixel(column, row) - second.get_pixel(column, row)
            if absf(delta.r) + absf(delta.g) + absf(delta.b) > 0.1:
                count += 1
            total += 1
    return float(count) / total

func sample_frames(stage: String):
    for frame in 5:
        await RenderingServer.frame_post_draw
    var started_at := Time.get_ticks_usec()
    var rendered := Engine.get_frames_drawn()
    var draw_calls := 0
    var intervals: Array[int] = []
    var last_draw := started_at
    while Time.get_ticks_usec() - started_at < 1500000:
        await RenderingServer.frame_post_draw
        var drawn_at := Time.get_ticks_usec()
        intervals.append(drawn_at - last_draw)
        last_draw = drawn_at
        draw_calls += RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)
    var elapsed := (last_draw - started_at) / 1000000.0
    intervals.sort()
    var count := intervals.size()
    print("DILLEN_PANEL_SAMPLE stage=%s seconds=%.2f frames=%d fps=%.1f calls=%.1f median_ms=%.1f p95_ms=%.1f max_ms=%.1f" % [
        stage, elapsed, count, (Engine.get_frames_drawn() - rendered) / elapsed, float(draw_calls) / count,
        intervals[floori((count - 1) * 0.5)] / 1000.0, intervals[ceili(count * 0.95) - 1] / 1000.0, intervals.back() / 1000.0])

func observe_clock():
    var last: int = current_scene.get_meta("dillen_publication", 0)
    if not current_scene.get_meta("dillen_paused", false):
        push_error("Clock sample must start paused")
        quit(1)
        return
    var start := Time.get_ticks_msec()
    var previous := start
    var count := 0
    var frames := Engine.get_frames_drawn()
    await click_and_present(Vector2(269, 35))
    while count < 26:
        await process_frame
        var publication: int = current_scene.get_meta("dillen_publication", 0)
        if publication == last:
            continue
        var now := Time.get_ticks_msec()
        count += 1
        print("DILLEN_CLOCK step=%d publication=%d delta_ms=%d elapsed_ms=%d frames=%d" % [count, publication, now-previous, now-start, Engine.get_frames_drawn()-frames])
        previous = now
        last = publication
        frames = Engine.get_frames_drawn()
    await click_and_present(Vector2(269, 35))
    print("DILLEN_CLOCK_COMPLETE")
    quit(0)

func exercise_layers() -> bool:
    var layers := {"terrain":915, "simplified_terrain":936, "diplomatic":1038, "region":1059, "supply":1081, "infrastructure":1101, "victorypoints":1123, "resources":1228, "political":956}
    for mode in layers:
        await click_and_present(Vector2(layers[mode], 654))
        var actual: String = current_scene.get_meta("dillen_mode", "")
        print("DILLEN_LAYER expected=%s actual=%s" % [mode,actual])
        if actual != mode:
            push_error("Map layer did not change: " + mode)
            return false
        await capture("panels-layer-" + mode)
    return true

func exercise_service_orders(center: Vector2) -> bool:
    await click_and_present(Vector2(1199, 135))
    for step in range(32):
        if current_scene.get_meta("dillen_distance") < 0.35:
            break
        mouse_button(center, MOUSE_BUTTON_WHEEL_UP, true)
        mouse_button(center, MOUSE_BUTTON_WHEEL_UP, false)
        await presented()
        await process_frame
    var before := await capture("panels-fleet")
    var sea := center + Vector2(124, 8)
    var published: int = current_scene.get_meta("dillen_publication", 0)
    var dialog := Rect2i(354, 148, 258, 324)
    mouse_button(sea, MOUSE_BUTTON_RIGHT, true, true)
    mouse_button(sea, MOUSE_BUTTON_RIGHT, false, true)
    await presented()
    var orders := await capture("panels-fleet-orders")
    if changed(before, orders, dialog) < 0.3 or current_scene.get_meta("dillen_publication") != published:
        push_error("Ctrl-right must open naval orders without issuing a move")
        return false
    await click_and_present(Vector2(419, 578))
    mouse_button(sea, MOUSE_BUTTON_RIGHT, true)
    mouse_button(sea, MOUSE_BUTTON_RIGHT, false)
    await presented()
    var direct := await capture("panels-fleet-moving")
    if changed(orders, direct, dialog) < 0.3 or current_scene.get_meta("dillen_publication") <= published:
        push_error("Fleet right-click did not issue a direct order")
        return false
    published = current_scene.get_meta("dillen_publication")
    await click_and_present(Vector2(1199, 199))
    var wing := await capture("panels-wing")
    var target := center + Vector2(42, -13)
    mouse_button(target, MOUSE_BUTTON_RIGHT, true)
    mouse_button(target, MOUSE_BUTTON_RIGHT, false)
    await presented()
    var missions := await capture("panels-air-orders")
    if changed(wing, missions, dialog) < 0.3 or current_scene.get_meta("dillen_publication") != published:
        push_error("Wing right-click did not open the mission selector")
        return false
    await click_and_present(Vector2(366, 175))
    await capture("panels-air-selected")
    await click_and_present(Vector2(618, 693))
    var submitted := await capture("panels-air-task")
    if current_scene.get_meta("dillen_publication") <= published or changed(missions, submitted, dialog) < 0.3:
        push_error("Accepting the first available air mission did not submit the order")
        return false
    print("DILLEN_SERVICE_ORDERS fleet_direct=ok fleet_ctrl=ok air_orders=ok air_submit=ok")
    return true

func exercise_panels(center: Vector2):
    var first_bookmark := OS.get_environment("DILLEN_SMOKE_1933") == "1"
    click(Vector2(112, 75 if first_bookmark else 120))
    await presented()
    for frame in 5:
        await process_frame
    drag(center, Vector2(-95.5, 28.5), MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_MASK_MIDDLE)
    await presented()
    for frame in 5:
        await process_frame
    click(center)
    await presented()
    for frame in 5:
        await process_frame
    await capture("panels-country")
    await sample_frames("country")
    click(Vector2(1158, 688))
    await presented()
    await process_frame
    var world := await capture("panels-world")
    await sample_frames("globe")
    if OS.get_environment("DILLEN_SERVICE_SMOKE") == "1":
        var service_passed := await exercise_service_orders(center)
        quit(0 if service_passed else 1)
        return
    if OS.get_environment("DILLEN_CLOCK_SMOKE") == "1":
        await observe_clock()
        return
    if OS.get_environment("DILLEN_MILITARY_SMOKE") == "1" and not await exercise_layers():
        quit(1)
        return
    var area := Rect2i(280, 220, 720, 440)
    var tabs := {"diplomacy": 373, "research": 569, "politics": 669, "espionage": 768, "production": 470}
    for panel in tabs:
        for step in 16:
            hover(Vector2(112 + step % 5, 13))
            await presented()
        hover(Vector2(tabs[panel], 40))
        await presented()
        var before := Time.get_ticks_usec()
        click(Vector2(tabs[panel], 40))
        await presented()
        await process_frame
        await RenderingServer.frame_post_draw
        print("DILLEN_PANEL_OPEN panel=%s elapsed_ms=%.1f" % [panel, (Time.get_ticks_usec() - before) / 1000.0])
        var opened := await capture("panels-" + panel)
        if changed(world, opened, area) < 0.5:
            push_error(panel + " did not cover the map")
            quit(1)
            return
        await sample_frames(panel)
        if panel == "diplomacy":
            var preview_area := Rect2i(131, 110, 756, 551)
            var picture_area := Rect2i(259, 125, 209, 321)
            var option := Vector2(643, 706)
            var controls := {"title": Vector2(206, 635), "info": Vector2(366, 631)}
            if first_bookmark:
                controls["locked"] = Vector2(406, 631)
            var details: Image
            for control in controls:
                await click_and_present(controls[control])
                details = await capture("panels-decision-" + control)
                if changed(opened, details, preview_area) < 0.75:
                    push_error("Decision preview did not cover the native event layout: " + control)
                    quit(1)
                    return
                await click_and_present(option)
                await RenderingServer.frame_post_draw
                if changed(opened, root.get_texture().get_image(), preview_area) > 0.2:
                    push_error("Decision preview did not close: " + control)
                    quit(1)
                    return
                print("DILLEN_DECISION_PREVIEW control=" + control)
            await click_and_present(Vector2(406, 651 if first_bookmark else 631))
            var event_id := "1001118" if first_bookmark else "1000002"
            var event_window := await capture("panels-event-" + event_id)
            if changed(opened, event_window, preview_area) < 0.75 or changed(details, event_window, picture_area) < 0.35:
                push_error("Decision did not open the event with its own picture: " + event_id)
                quit(1)
                return
            await click_and_present(option)
            var acknowledged := await capture("panels-event-" + event_id + "-closed")
            if changed(opened, acknowledged, preview_area) > 0.2:
                push_error("Event option did not return to diplomacy: " + event_id)
                quit(1)
                return
            print("DILLEN_DECISION_EVENT acknowledged=" + event_id)
            if first_bookmark:
                quit()
                return
            await click_and_present(Vector2(241, 464))
            var actions := await capture("panels-diplomatic-actions")
            var dialog_area := Rect2i(330, 35, 458, 415)
            await click_and_present(Vector2(543, 533))
            var treaty := await capture("panels-treaty")
            if changed(actions, treaty, dialog_area) < 0.45:
                push_error("The enabled access action did not open its confirmation")
                quit(1)
                return
            await click_and_present(Vector2(443, 445))
            await RenderingServer.frame_post_draw
            if changed(actions, root.get_texture().get_image(), dialog_area) > 0.2:
                push_error("Dismissing the access proposal did not restore the diplomacy page")
                quit(1)
                return
            print("DILLEN_TREATY_DIALOG request_access=opened cancel=restored")
        if panel == "research":
            await click_and_present(Vector2(485, 270))
            await capture("panels-technology")
            hover(Vector2(878, 675))
            await presented()
            await create_timer(0.9).timeout
            await capture("panels-technology-tooltip")
            await click_and_present(Vector2(1124, 661))
        if panel == "politics":
            await click_and_present(Vector2(375, 623))
            await capture("panels-laws")
            await click_and_present(Vector2(476, 581))
        if panel == "espionage":
            click(Vector2(240, 545))
            await presented()
            await process_frame
            await capture("panels-intel-selected")
        if panel == "production":
            await click_and_present(Vector2(244, 159))
            await click_and_present(Vector2(315, 173))
            await click_and_present(Vector2(315, 199))
            await capture("panels-division")
            await click_and_present(Vector2(359, 743))
            click(Vector2(429, 164))
            await presented()
            await process_frame
            var builder := await capture("panels-builder")
            if changed(opened, builder, area) < 0.25:
                push_error("No air builder after opening production")
                quit(1)
                return
            click(Vector2(346, 738))
            await presented()
            await process_frame
            var returned := await capture("panels-returned")
            if changed(opened, returned, area) > 0.05:
                push_error("Air builder did not return to production")
                quit(1)
                return
        click(Vector2(1123, 96))
        await presented()
        await process_frame
        var closed := await capture("panels-" + panel + "-closed")
        if changed(world, closed, area) > 0.05:
            push_error(panel + " did not close")
            quit(1)
            return
    await sample_frames("globe_return")
    var before_running: int = current_scene.get_meta("dillen_publication", 0)
    await click_and_present(Vector2(269, 35))
    if current_scene.get_meta("dillen_paused", true):
        push_error("Map host did not resume")
        quit(1)
        return
    await sample_frames("running")
    await click_and_present(Vector2(269, 35))
    var after_running: int = current_scene.get_meta("dillen_publication", 0)
    if not current_scene.get_meta("dillen_paused", false) or after_running <= before_running:
        push_error("Map host did not advance and return to pause")
        quit(1)
        return
    print("DILLEN_PANEL_PROGRESS from=%d to=%d" % [before_running, after_running])
    if not first_bookmark:
        await click_and_present(Vector2(863, 40))
        var theatre := await capture("panels-theatre")
        if changed(world, theatre, area) < 0.5:
            push_error("Theatre did not cover the map")
            quit(1)
            return
        await click_and_present(Vector2(1123, 96))
        await click_and_present(Vector2(470, 40))
        var before_order := await capture("panels-production-before-order")
        if changed(world, before_order, area) < 0.5 or changed(theatre, before_order, area) < 0.25:
            push_error("Production did not reopen after theatre")
            quit(1)
            return
        await click_and_present(Vector2(244, 159))
        await click_and_present(Vector2(315, 173))
        await click_and_present(Vector2(315, 199))
        var order_publication: int = current_scene.get_meta("dillen_publication", 0)
        await click_and_present(Vector2(923, 746))
        var queued := await capture("panels-production-queued")
        var queued_publication: int = current_scene.get_meta("dillen_publication", 0)
        var first_row := changed(before_order, queued, Rect2i(194, 280, 478, 34))
        var remaining_rows := changed(before_order, queued, Rect2i(194, 333, 478, 218))
        print("DILLEN_DIVISION_ORDER from=%d to=%d first_row=%.3f remaining_rows=%.3f" % [
            order_publication, queued_publication, first_row, remaining_rows])
        if not current_scene.get_meta("dillen_paused", false) or queued_publication <= order_publication:
            push_error("Division order did not publish a new state while paused")
            quit(1)
            return
        if first_row < 0.1 or remaining_rows > 0.05:
            push_error("Expected one new production queue row after the division order")
            quit(1)
            return
        if OS.get_environment("DILLEN_MILITARY_SMOKE") == "1":
            await click_and_present(Vector2(1123, 96))
            var before_chain := await capture("panels-before-chain")
            var visible: int = current_scene.get_meta("dillen_visible", 0)
            var cells: int = current_scene.get_meta("dillen_cells", 0)
            if visible <= 0 or visible >= cells:
                push_error("Map did not receive a partial visibility mask")
                quit(1)
                return
            await click_and_present(Vector2(1266, 70))
            var closed_list := await capture("panels-outliner-closed")
            var list_area := Rect2i(1065, 89, 204, 95)
            if changed(before_chain, closed_list, list_area) < 0.1:
                push_error("The outliner header did not collapse the list")
                quit(1)
                return
            await click_and_present(Vector2(1266, 70))
            await click_and_present(Vector2(1069, 105))
            var expanded := await capture("panels-expanded")
            if changed(before_chain, expanded, Rect2i(1060, 121, 213, 178)) < 0.1:
                push_error("Expanding the theatre did not reveal its children")
                quit(1)
                return
            await click_and_present(Vector2(1069, 105))
            await click_and_present(Vector2(1120, 105))
            var chain := await capture("panels-chain")
            var side := Rect2i(20, 181, 314, 125)
            if changed(before_chain, chain, side) < 0.35:
                push_error("Outliner did not open a formation")
                quit(1)
                return
            for step in range(32):
                if current_scene.get_meta("dillen_distance") < 0.35:
                    break
                mouse_button(center, MOUSE_BUTTON_WHEEL_UP, true)
                mouse_button(center, MOUSE_BUTTON_WHEEL_UP, false)
                await presented()
                await process_frame
            var distance: float = current_scene.get_meta("dillen_distance")
            var markers := await capture("panels-markers")
            var links: int = current_scene.get_meta("dillen_links", 0)
            print("DILLEN_HIERARCHY links=%d" % links)
            if links == 0:
                push_error("No projected subordinate links for the selected theatre")
                quit(1)
                return
            var destination := center + Vector2(-32, 13)
            var before_hq: int = current_scene.get_meta("dillen_publication", 0)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, true)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, false)
            await presented()
            var ordered_hq := await capture("panels-hq-march")
            var after_hq: int = current_scene.get_meta("dillen_publication", 0)
            var path_values: int = current_scene.get_meta("dillen_path_values", 0)
            var bands: int = current_scene.get_meta("dillen_path_bands", 0)
            var pointers: int = current_scene.get_meta("dillen_path_pointers", 0)
            print("DILLEN_HQ_PATH values=%d bands=%d pointers=%d" % [path_values, bands, pointers])
            if bands < 1 or pointers < 1 or path_values < 10 or after_hq <= before_hq or changed(markers, ordered_hq, Rect2i(20, 314, 323, 29)) <= 0.0:
                push_error("A theatre with dispersed children could not march independently")
                quit(1)
                return
            await click_and_present(Vector2(325, 326))
            print("DILLEN_HQ_ORDER from=%d to=%d" % [before_hq, after_hq])
            if current_scene.get_meta("dillen_path_values", 0) != 0:
                push_error("Halted headquarters retained a movement path")
                quit(1)
                return
            await click_and_present(Vector2(568, 343))
            var attached := await capture("panels-attached")
            var attached_links: int = current_scene.get_meta("dillen_links", 0)
            var before_detach: int = current_scene.get_meta("dillen_publication", 0)
            await click_and_present(Vector2(109, 356))
            var locked := await capture("panels-locked-parent")
            if attached_links < 1 or changed(attached, locked, Rect2i(354, 140, 181, 306)) > 0.1 or current_scene.get_meta("dillen_publication", 0) != before_detach:
                push_error("Map click missed its hierarchy or allowed replacing an existing parent")
                quit(1)
                return
            await click_and_present(Vector2(43, 356))
            await capture("panels-detached")
            var after_detach: int = current_scene.get_meta("dillen_publication", 0)
            var detached_links: int = current_scene.get_meta("dillen_links", 0)
            print("DILLEN_PARENT_DETACH publication=%d->%d links=%d->%d" % [before_detach, after_detach, attached_links, detached_links])
            if after_detach <= before_detach or detached_links >= attached_links:
                push_error("Detachment did not remove the selected formation's parent link")
                quit(1)
                return
            await click_and_present(Vector2(109, 356))
            if current_scene.get_meta("dillen_publication", 0) != after_detach:
                push_error("Detaching an unassigned formation changed world state")
                quit(1)
                return
            await click_and_present(Vector2(43, 356))
            await capture("panels-parent-picker")
            await click_and_present(Vector2(438, 180))
            var reattached := await capture("panels-reattached")
            var after_attach: int = current_scene.get_meta("dillen_publication", 0)
            print("DILLEN_PARENT_ATTACH publication=%d->%d links=%d" % [after_detach, after_attach, current_scene.get_meta("dillen_links", 0)])
            if after_attach <= after_detach:
                push_error("Choosing a valid parent did not attach the formation")
                quit(1)
                return
            await click_and_present(Vector2(145, 169))
            var superior := await capture("panels-superior")
            var superior_links: int = current_scene.get_meta("dillen_links", 0)
            var superior_change := changed(reattached, superior, Rect2i(55, 200, 253, 18))
            print("DILLEN_HIERARCHY_PARENT links=%d change=%.4f" % [superior_links, superior_change])
            if superior_links < 1 or superior_change <= 0.0 or current_scene.get_meta("dillen_publication", 0) != after_attach:
                push_error("Selecting a superior via the unit panel did not update the hierarchy without a world write")
                quit(1)
                return
            await click_and_present(Vector2(128, 516))
            var subordinate := await capture("panels-subordinate")
            var subordinate_links: int = current_scene.get_meta("dillen_links", 0)
            var subordinate_change := changed(superior, subordinate, Rect2i(55, 200, 253, 18))
            print("DILLEN_HIERARCHY_CHILD links=%d change=%.4f" % [subordinate_links, subordinate_change])
            if subordinate_links < 1 or subordinate_change <= 0.0 or current_scene.get_meta("dillen_publication", 0) != after_attach:
                push_error("Selecting a subordinate via the unit panel did not restore its hierarchy")
                quit(1)
                return
            await click_and_present(Vector2(1120, 105))
            await click_and_present(center)
            var selection := await capture("panels-formation")
            var change := changed(markers, selection, Rect2i(15, 108, 325, 564))
            var before_move: int = current_scene.get_meta("dillen_publication", 0)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, true, true)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, false)
            await presented()
            var tactics := await capture("panels-tactics")
            var orders_area := Rect2i(354, 148, 258, 324)
            var opened := changed(selection, tactics, orders_area)
            if opened < 0.3 or current_scene.get_meta("dillen_publication", 0) != before_move:
                push_error("Ctrl-right must open the orders dialog without issuing a move")
                quit(1)
                return
            await click_and_present(Vector2(419, 478))
            var cancelled := await capture("panels-tactics-cancel")
            if changed(tactics, cancelled, orders_area) < 0.3 or current_scene.get_meta("dillen_publication", 0) != before_move:
                push_error("Cancelling the tactical dialog changed orders or left it open")
                quit(1)
                return
            mouse_button(destination, MOUSE_BUTTON_RIGHT, true, true)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, false, true)
            await presented()
            await click_and_present(Vector2(388, 186))
            await click_and_present(Vector2(555, 478))
            print("DILLEN_TACTICAL_ORDER dialog=%.3f cancelled_without_command=true" % opened)
            var ordered := await capture("panels-ordered")
            var after_move: int = current_scene.get_meta("dillen_publication", 0)
            var changed_order := changed(selection, ordered, Rect2i(20, 314, 323, 29))
            print("DILLEN_FORMATION_ORDER from=%d to=%d change=%.3f" % [before_move, after_move, changed_order])
            if after_move <= before_move or changed_order <= 0.0:
                push_error("Map order did not update a paused formation")
                quit(1)
                return
            await click_and_present(Vector2(325, 326))
            var stopped := await capture("panels-order-stop")
            if current_scene.get_meta("dillen_path_values", 0) != 0 or changed(ordered, stopped, Rect2i(20, 314, 323, 29)) <= 0.0:
                push_error("Cancelling the order did not clear the route")
                quit(1)
                return
            await click_and_present(Vector2(269, 35))
            drag(destination, Vector2(1, 0), MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MASK_RIGHT)
            await presented()
            await click_and_present(Vector2(269, 35))
            var running_order := await capture("panels-running-order")
            if changed(stopped, running_order, Rect2i(20, 314, 323, 29)) <= 0.0:
                push_error("Moving a formation while running did not display an order")
                quit(1)
                return
            await click_and_present(Vector2(325, 326))
            await click_and_present(Vector2(331, 188))
            var box_start := center + Vector2(-131, -125)
            var box_delta := Vector2(158, 158)
            mouse_button(box_start, MOUSE_BUTTON_LEFT, true)
            var motion := InputEventMouseMotion.new()
            motion.position = box_start + box_delta
            motion.global_position = motion.position
            motion.relative = box_delta
            motion.button_mask = MOUSE_BUTTON_MASK_LEFT
            root.push_input(motion, true)
            await presented()
            var shown_box: Rect2i = current_scene.get_meta("dillen_box", Rect2i())
            await capture("panels-box")
            mouse_button(motion.position, MOUSE_BUTTON_LEFT, false)
            await presented()
            var units: int = current_scene.get_meta("dillen_selection_count", 0)
            var group_links: int = current_scene.get_meta("dillen_links", 0)
            await capture("panels-selection")
            print("DILLEN_GROUP_SELECT units=%d links=%d box=%s" % [units, group_links, shown_box])
            if units < 2 or group_links < 1 or shown_box.size != Vector2i(box_delta):
                push_error("Box selection did not publish the formation group")
                quit(1)
                return
            await click_and_present(Vector2(311, 153))
            if current_scene.get_meta("dillen_selection_count", 0) != units - 1:
                push_error("A removed formation stayed in the selection")
                quit(1)
                return
            var before_group: int = current_scene.get_meta("dillen_publication", 0)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, true)
            mouse_button(destination, MOUSE_BUTTON_RIGHT, false)
            await presented()
            await capture("panels-group-order")
            var group_paths: int = current_scene.get_meta("dillen_path_values", 0)
            bands = current_scene.get_meta("dillen_path_bands", 0)
            pointers = current_scene.get_meta("dillen_path_pointers", 0)
            print("DILLEN_GROUP_ORDER values=%d bands=%d pointers=%d" % [group_paths, bands, pointers])
            if bands < 2 or pointers < 2 or group_paths < 20 or current_scene.get_meta("dillen_publication", 0) <= before_group:
                push_error("Selected formations did not receive a group order")
                quit(1)
                return
            await click_and_present(Vector2(263, 219))
            if current_scene.get_meta("dillen_selection_count", 0) != 1:
                push_error("Selecting only one formation did not reopen its detail")
                quit(1)
                return
            await click_and_present(Vector2(331, 188))
            if current_scene.get_meta("dillen_path_bands", 0) != 0 or current_scene.get_meta("dillen_path_pointers", 0) < 2:
                push_error("Clearing selection must hide the route bands but retain moving pointers")
                quit(1)
                return
            await click_and_present(destination)
            var province := await capture("panels-site")
            var before_site: int = current_scene.get_meta("dillen_publication", 0)
            await click_and_present(Vector2(143, 721))
            if current_scene.get_meta("dillen_publication", 0) != before_site:
                push_error("An unresearched building entered production")
                quit(1)
                return
            await click_and_present(Vector2(20, 721))
            hover(Vector2(393, 441))
            await presented()
            await process_frame
            var building := await capture("panels-site-building")
            var after_site: int = current_scene.get_meta("dillen_publication", 0)
            print("DILLEN_SITE_ORDER from=%d to=%d" % [before_site,after_site])
            if after_site <= before_site or changed(province, building, Rect2i(38, 710, 88, 23)) == 0.0:
                push_error("Building icon did not add a visible layer")
                quit(1)
                return
            await click_and_present(Vector2(20, 721))
            hover(Vector2(393, 441))
            await presented()
            var extended := await capture("panels-site-series")
            if current_scene.get_meta("dillen_publication", 0) <= after_site or changed(building, extended, Rect2i(38, 710, 88, 23)) == 0.0:
                push_error("The second construction order did not add a layer")
                quit(1)
                return
            var journal_area := Rect2i(475, 684, 350, 108)
            var order_text := Rect2i(559, 731, 142, 60)
            await click_and_present(Vector2(798, 673))
            hover(Vector2(393, 441))
            await presented()
            var filtered := await capture("panels-log-filtered")
            if changed(extended, filtered, order_text) < 0.1:
                push_error("Hiding unit orders did not filter the journal")
                quit(1)
                return
            await click_and_present(Vector2(798, 673))
            await click_and_present(Vector2(888, 673))
            var closed_log := await capture("panels-log-closed")
            await click_and_present(Vector2(886, 788))
            hover(Vector2(393, 441))
            await presented()
            var open_log := await capture("panels-log-open")
            if changed(extended, closed_log, journal_area) < 0.15 or changed(extended, open_log, order_text) > 0.05:
                push_error("The journal did not return after closing and reopening")
                quit(1)
                return
            print("DILLEN_JOURNAL filter=ok reopen=ok")
            await click_and_present(Vector2(470, 40))
            var production := await capture("panels-site-production")
            if changed(queued, production, Rect2i(194, 329, 475, 90)) < 0.025:
                push_error("The construction order did not reach production")
                quit(1)
                return
            await click_and_present(Vector2(1123, 96))
            for step in range(19):
                mouse_button(center, MOUSE_BUTTON_WHEEL_UP, true)
                mouse_button(center, MOUSE_BUTTON_WHEEL_UP, false)
                await presented()
            var near_markers := await capture("panels-markers-near")
            var near_distance: float = current_scene.get_meta("dillen_distance", 0.0)
            print("DILLEN_GROUP_ZOOM far=%.4f near=%.4f pointers=%d" % [distance, near_distance, current_scene.get_meta("dillen_path_pointers", 0)])
            await click_and_present(Vector2(335, 122))
            var near_route := await capture("panels-route-near")
            var route_change := changed(near_markers, near_route, Rect2i(283, 215, 104, 120))
            print("DILLEN_GROUP_ROUTE bands=%d change=%.4f" % [current_scene.get_meta("dillen_path_bands", 0), route_change])
            if near_distance >= distance or current_scene.get_meta("dillen_path_bands", 0) != 1 or route_change <= 0.0:
                push_error("Selecting a moving near counter did not display its route")
                quit(1)
                return
            if not await exercise_leaders(near_route):
                quit(1)
                return
            await click_and_present(Vector2(331, 188))
            for step in range(14):
                mouse_button(center, MOUSE_BUTTON_WHEEL_DOWN, true)
                mouse_button(center, MOUSE_BUTTON_WHEEL_DOWN, false)
                await presented()
            await capture("panels-markers-back")
            var focus: Vector2 = current_scene.get_meta("dillen_focus")
            await click_and_present(Vector2(968, 711))
            await capture("panels-located")
            var next_focus: Vector2 = current_scene.get_meta("dillen_focus")
            print("DILLEN_FORMATION visible=%d cells=%d distance=%.3f change=%.3f focus=%s to=%s" % [
                visible, cells, distance, change, focus, next_focus])
            if change < 0.005 or focus.is_equal_approx(next_focus):
                push_error("Formation picking or minimap focus failed")
                quit(1)
                return
    print("DILLEN_PANELS_READY")
    quit()

func exercise_leaders(unassigned: Image) -> bool:
    await click_and_present(Vector2(180, 191))
    var picker := await capture("panels-leaders")
    var window := Rect2i(378, 214, 475, 425)
    var title := Rect2i(109, 185, 140, 14)
    if changed(unassigned, picker, window) < 0.3:
        push_error("Leader selector did not open")
        return false
    var candidate := Rect2i()
    for row_index in range(12):
        var top := 294 + row_index * 36
        var bottom := 330 + row_index * 36
        if picker.get_pixel(498, top).v > 0.25:
            candidate = Rect2i(365, top, 530, bottom - top)
            break
    if not candidate.has_area():
        push_error("No eligible division commander visible in name order")
        return false
    var row_center := candidate.get_center().y
    var before_rank: int = current_scene.get_meta("dillen_publication", 0)
    await click_and_present(Vector2(846, row_center))
    var promoted := await capture("panels-leader-promoted")
    var after_promotion: int = current_scene.get_meta("dillen_publication", 0)
    var stars := Rect2i(630, candidate.position.y + 6, 35, 20)
    var new_highlights := 0
    for row in range(stars.position.y, stars.end.y):
        for column in range(stars.position.x, stars.end.x):
            if promoted.get_pixel(column, row).v > picker.get_pixel(column, row).v + 0.2:
                new_highlights += 1
    if after_promotion <= before_rank or new_highlights == 0:
        push_error("Promotion did not publish and refresh the rank strip in place")
        return false
    for point in [Vector2i(498, candidate.position.y), Vector2i(498, candidate.end.y - 1),
            Vector2i(candidate.position.x, row_center), Vector2i(candidate.end.x - 1, row_center)]:
        if promoted.get_pixelv(point).v > 0.05:
            push_error("Ineligible leader has no black frame at " + str(point))
            return false
    await click_and_present(Vector2(498, row_center))
    var blocked := await capture("panels-leader-blocked")
    if current_scene.get_meta("dillen_publication", 0) != after_promotion or changed(promoted, blocked, title) != 0.0 or changed(promoted, blocked, Rect2i(378, 205, 430, 60)) != 0.0:
        push_error("Clicking an ineligible commander changed the unit or closed the selector")
        return false
    await click_and_present(Vector2(878, row_center))
    var restored := await capture("panels-leader-demoted")
    var after_demotion: int = current_scene.get_meta("dillen_publication", 0)
    var banner := Rect2i(373, candidate.position.y, 450, candidate.size.y)
    if after_demotion <= after_promotion or changed(picker, restored, banner) != 0.0 or changed(picker, restored, stars) != 0.0:
        push_error("Demoting the blocked leader did not immediately restore the original banner and rank")
        return false
    print("DILLEN_LEADER_RANK promoted=ok blocked=ok demoted=ok row=%d" % row_center)
    await click_and_present(Vector2(638, 281))
    await click_and_present(Vector2(638, 281))
    await capture("panels-leaders-rank")
    await click_and_present(Vector2(498, 310))
    var assigned := await capture("panels-leader-assigned")
    var caption := Rect2i(353, 105, 13, 43)
    var renamed := changed(unassigned, assigned, caption)
    if changed(assigned, picker, window) < 0.25 or changed(unassigned, assigned, title) == 0.0 or renamed == 0.0:
        push_error("Commander assignment did not update both the unit panel and near marker")
        return false
    await click_and_present(Vector2(180, 191))
    await click_and_present(Vector2(410, 745))
    var dismissed := await capture("panels-leader-dismissed")
    if changed(assigned, dismissed, title) == 0.0 or changed(unassigned, dismissed, caption) >= renamed:
        push_error("Commander dismissal did not clear the near marker")
        return false
    print("DILLEN_LEADER assigned=ok dismissed=ok marker=%.3f" % renamed)
    return true

func exercise_lobby(initial: Image):
    var area := Rect2i(23, 634, 710, 124)
    var cursor := Vector2(220, 685)
    mouse_button(cursor, MOUSE_BUTTON_WHEEL_UP, true)
    mouse_button(cursor, MOUSE_BUTTON_WHEEL_UP, false)
    await presented()
    var previous := await capture("lobby-wheel")
    await click_and_present(Vector2(765, 754))
    var bottom := await capture("lobby-bottom")
    drag(Vector2(765, 738), Vector2(0, -70), MOUSE_BUTTON_LEFT, MOUSE_BUTTON_MASK_LEFT)
    await presented()
    var dragged := await capture("lobby-drag")
    await click_and_present(Vector2(112, 120))
    var next := await capture("lobby-bookmark")
    var wheel_delta := changed(initial, previous, area)
    var restore_delta := changed(initial, bottom, area)
    var drag_delta := changed(bottom, dragged, area)
    var bookmark_delta := changed(initial, next, area)
    print("DILLEN_LOBBY_SCROLL wheel=", wheel_delta, " restore=", restore_delta, " drag=", drag_delta, " bookmark=", bookmark_delta)
    if minf(wheel_delta, minf(drag_delta, bookmark_delta)) < 0.02 or restore_delta > 0.01:
        push_error("Lobby text scrolling or bookmark change failed")
        quit(1)
        return
    print("DILLEN_LOBBY_READY")
    quit(0)

func exercise():
    await process_frame
    await capture("map-menu")
    var center := root.get_visible_rect().size / 2.0
    var single := center + Vector2(-309, 250)
    mouse_button(single, MOUSE_BUTTON_LEFT, true)
    mouse_button(single, MOUSE_BUTTON_LEFT, false)
    await presented()
    await process_frame
    var lobby := await capture("map-lobby")
    if OS.get_environment("DILLEN_LOBBY_SMOKE") == "1":
        await exercise_lobby(lobby)
        return
    if OS.get_environment("DILLEN_PANEL_SMOKE") == "1":
        await exercise_panels(center)
        return
    var camera := root.get_camera_3d()
    var original := camera.global_transform
    drag(Vector2(90, 60), Vector2(30, 18), MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_MASK_MIDDLE)
    await presented()
    if not camera.global_transform.is_equal_approx(original):
        push_error("Dragging over the lobby also moved the camera")
        quit(1)
        return
    drag(Vector2(70, 56), Vector2(30, 18), MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_MASK_MIDDLE)
    await presented()
    if not camera.global_transform.is_equal_approx(original):
        push_error("Map drag leaked through the bookmark panel")
        quit(1)
        return
    drag(center, Vector2(30, 18), MOUSE_BUTTON_RIGHT, MOUSE_BUTTON_MASK_RIGHT)
    await presented()
    if not camera.global_transform.is_equal_approx(original):
        push_error("Right click dragged the camera")
        quit(1)
        return
    drag(center, Vector2(30, 18), MOUSE_BUTTON_LEFT, MOUSE_BUTTON_MASK_LEFT)
    await presented()
    if not camera.global_transform.is_equal_approx(original):
        push_error("Left click dragged the camera")
        quit(1)
        return
    drag(center, Vector2(30, 18), MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_MASK_MIDDLE)
    await presented()
    if camera.global_transform.is_equal_approx(original):
        push_error("Middle drag did not move the camera")
        quit(1)
        return
    var moved := camera.global_transform
    mouse_button(center, MOUSE_BUTTON_WHEEL_UP, true)
    mouse_button(center, MOUSE_BUTTON_WHEEL_UP, false)
    await presented()
    if camera.global_transform.is_equal_approx(moved):
        push_error("Wheel did not change camera zoom")
        quit(1)
        return
    await process_frame
    await capture("map-moved")
    mouse_button(center, MOUSE_BUTTON_LEFT, true)
    mouse_button(center, MOUSE_BUTTON_LEFT, false)
    await presented()
    for frame in 5:
        await process_frame
    await capture("map-ocean")
    var land := center + Vector2(220, -158)
    mouse_button(land, MOUSE_BUTTON_LEFT, true)
    mouse_button(land, MOUSE_BUTTON_LEFT, false)
    await presented()
    for frame in 5:
        await process_frame
    await capture("map-pick")
    for frame in 32:
        mouse_button(land, MOUSE_BUTTON_WHEEL_UP, true)
        mouse_button(land, MOUSE_BUTTON_WHEEL_UP, false)
    await presented()
    await create_timer(1.7).timeout
    await capture("map-near")
    var closest := camera.global_transform
    mouse_button(land, MOUSE_BUTTON_WHEEL_UP, true)
    mouse_button(land, MOUSE_BUTTON_WHEEL_UP, false)
    await presented()
    if not closest.is_equal_approx(camera.global_transform):
        push_error("Wheel failed to reach the declared maximum zoom")
        quit(1)
        return
    drag(center, Vector2(420, 72), MOUSE_BUTTON_MIDDLE, MOUSE_BUTTON_MASK_MIDDLE)
    await presented()
    await process_frame
    await capture("map-near-moved")
    mouse_button(center, MOUSE_BUTTON_WHEEL_DOWN, true)
    mouse_button(center, MOUSE_BUTTON_WHEEL_DOWN, false)
    await presented()
    await create_timer(0.25).timeout
    await capture("map-faded")
    var play := root.get_visible_rect().size - Vector2(123, 113)
    click(play)
    await presented()
    await process_frame
    var world := await capture("map-world")
    hover(Vector2(114, 13))
    await presented()
    await create_timer(1.0).timeout
    var tooltip := await capture("map-tooltip")
    var tooltip_area := Rect2i(120, 18, 320, 70)
    if changed(world, tooltip, tooltip_area) < 0.2:
        push_error("Hover did not paint the declared resource tooltip")
        quit(1)
        return
    print("DILLEN_TOOLTIP_MOVE_START")
    for step in 48:
        hover(Vector2(114 + (step % 5) - 2, 13))
        await presented()
    var moved_tooltip := await capture("map-tooltip-moved")
    if changed(world, moved_tooltip, tooltip_area) < 0.2:
        push_error("Tooltip disappeared while moving inside the same resource")
        quit(1)
        return
    print("DILLEN_TOOLTIP_MOVE_READY")
    hover(center)
    await presented()
    await process_frame
    var cleared := await capture("map-tooltip-cleared")
    if changed(world, cleared, tooltip_area) > 0.05:
        push_error("Tooltip remained after leaving the resource")
        quit(1)
        return
    var area := Rect2i(280, 220, 720, 440)
    for panel in ["production", "diplomacy"]:
        click(Vector2(470 if panel == "production" else 373, 40))
        await presented()
        await process_frame
        var opened := await capture("map-" + panel)
        if changed(world, opened, area) < 0.5:
            push_error(panel + " did not cover the map")
            quit(1)
            return
        click(Vector2(1123, 96))
        await presented()
        await process_frame
        var closed := await capture("map-" + panel + "-closed")
        if changed(world, closed, area) > 0.05:
            push_error(panel + " did not return to the original map")
            quit(1)
            return
    click(center)
    await presented()
    for frame in 5:
        await process_frame
    var province := await capture("map-province")
    if changed(world, province, Rect2i(8, 510, 155, 268)) < 0.5:
        push_error("In-world click did not publish the province panel")
        quit(1)
        return
    print("DILLEN_MAP_INPUT_READY")
    quit()
