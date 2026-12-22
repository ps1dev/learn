-- Grabs the picture on the screen after SHOT_FRAME vertical blanks, writes
-- it raw to SHOT_OUT.raw and its size to SHOT_OUT.txt, then quits.
local count = 0
screenshotListener = PCSX.Events.createEventListener('GPU::Vsync', function()
    count = count + 1
    if count ~= tonumber(os.getenv('SHOT_FRAME')) then return end
    local out = os.getenv('SHOT_OUT')
    local shot = PCSX.GPU.takeScreenShot()
    local raw = Support.File.open(out .. '.raw', 'TRUNCATE')
    raw:writeMoveSlice(shot.data)
    raw:close()
    local info = Support.File.open(out .. '.txt', 'TRUNCATE')
    info:write(string.format('%d %d %d', shot.width, shot.height, tonumber(shot.bpp)))
    info:close()
    PCSX.quit(0)
end)
