-- CI input: hold Start on the pad in port 1, every frame, so the example can
-- read a decoded press back. Port 1 has a connected digital pad by default.
-- The listener survives a reset, unlike a one-shot override.
PCSX.Events.createEventListener('GPU::Vsync', function()
    PCSX.SIO0.slots[1].pads[1].setOverride(PCSX.CONSTS.PAD.BUTTON.START)
end)
