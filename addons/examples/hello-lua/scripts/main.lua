-- Phase 5: foreground-only Lua 5.4 add-on. JSON declares the widget IDs.
local count = 0
local function show_count()
    watch.set_text("result", "Count: " .. count)
end
local function show_status(rc, ok)
    if rc == watch.OK then watch.set_text("result", ok)
    else watch.set_text("result", "SDK status: " .. rc) end
end
function on_start()
    show_count()
end
function on_event(kind, id, value, text, token, status)
    if kind == "click" then
        if id == "tap" then count = count + 1; show_count()
        elseif id == "reset" then count = 0; show_count()
        elseif id == "battery" then
            local rc, pct = watch.battery()
            if rc == watch.OK then show_status(rc, "Battery: " .. pct .. "%")
            else show_status(rc, "") end
        elseif id == "save" then
            local rc = watch.storage_write("count.txt", tostring(count))
            show_status(rc, "Saving...")
        elseif id == "load" then
            local rc = watch.storage_read("count.txt")
            show_status(rc, "Loading...")
        elseif id == "exit" then watch.exit() end
    elseif kind == "storage" then
        if status == watch.OK and text and #text > 0 then
            count = tonumber(text) or 0
            show_count()
        else show_status(status, "Saved") end
    end
end
