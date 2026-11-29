-- User starts the service explicitly. No auto-start or hardware wake.
local timer
function on_background_start()
    local rc, handle = watch.timer(60000, 60000, true)
    assert(rc == watch.OK)
    timer = handle
end
function on_event(kind, id, value, text, token, status)
    if kind == "click" and id == "exit" then
        watch.exit()
    elseif kind == "click" and id == "start" then
        local rc, handle = watch.timer(60000, 60000, true)
        if rc ~= watch.OK then
            watch.set_text("status", "Background permission required")
            return
        end
        timer = handle
        rc = watch.background()
        if rc ~= watch.OK then
            watch.cancel_timer(timer)
            timer = nil
            watch.set_text("status", "Could not start background service")
        end
    elseif kind == "timer" and token == timer then
        local rc, battery = watch.battery()
        if rc == watch.OK then
            watch.storage_write("battery.txt", tostring(battery), true)
        end
    end
end
