-- CI input for the save example. The program asks for each of these by number
-- (see enum Lua in save.cpp): buttons to hold on the pad in port 1, and
-- pulling the card out of slot 1 and putting it back.
local button = PCSX.CONSTS.PAD.BUTTON
local pad = PCSX.SIO0.slots[1].pads[1]
local held = {}

local function hold(...)
    local buttons = { ... }
    return function()
        for _, b in ipairs(held) do pad.clearOverride(b) end
        held = buttons
        for _, b in ipairs(held) do pad.setOverride(b) end
    end
end

PCSX.execSlots[1] = hold()
PCSX.execSlots[2] = hold(button.CROSS)
PCSX.execSlots[3] = hold(button.START, button.CROSS)
PCSX.execSlots[4] = hold(button.TRIANGLE)
PCSX.execSlots[5] = hold(button.RIGHT)
PCSX.execSlots[6] = hold(button.DOWN)
PCSX.execSlots[7] = hold(button.LEFT)

PCSX.execSlots[8] = function() PCSX.settings.emulator.Mcd1Inserted = false end
PCSX.execSlots[9] = function() PCSX.settings.emulator.Mcd1Inserted = true end
