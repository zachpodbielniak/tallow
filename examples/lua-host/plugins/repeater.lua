-- queues the track again, then tries a bad request the host refuses
function on_track(title)
	app.log("queued " .. app.queue(title, 2) .. " more")
	local ok, err = pcall(app.queue, title, -1)
	app.log("refused: " .. tostring(err))
end
function on_stop()
	app.log("io is " .. tostring(io) .. ", os.execute is " .. tostring(os.execute))
	error("boom on stop")
end
