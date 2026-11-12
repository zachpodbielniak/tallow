-- announces each track, using the host's app.track() table
function on_start() app.log("ready") end
function on_track(title)
	local t = app.track()
	app.log("now playing " .. title .. " by " .. t.artist)
end
