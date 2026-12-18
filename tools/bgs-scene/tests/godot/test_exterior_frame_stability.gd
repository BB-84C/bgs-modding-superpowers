extends SceneTree

const View = preload("res://exterior_view.gd")

func _initialize() -> void:
	var sample := View.FrameStability.new()
	var pose := {"eye":[1,2,3],"look_at":[1,2,4],"fov":70}
	sample.begin(pose, 3, false)
	var ok := true
	# A matching pair can still be followed by a shader specialization.
	for i in 5:
		var done := sample.accept("A" if i < 2 else "B")
		ok = ok and done == (i == 4)
	ok = ok and sample.warmup and sample.readbacks == 5 and not sample.unstable
	sample.discard_warmup()
	ok = ok and not sample.warmup and sample.warmup_readbacks == 5 and sample.dirty
	# Counts from the discarded image must not be used as a formal match.
	ok = ok and not sample.accept("B") and not sample.accept("B") and sample.accept("B")
	ok = ok and sample.readbacks == 3 and not sample.dirty
	# A request ID alone isn't a scene change. Hot frames are still read once.
	sample.begin(pose.duplicate(true), 3, false)
	ok = ok and not sample.dirty and not sample.warmup and sample.accept("") and sample.readbacks == 1
	for i in 3:
		if i == 0: pose.eye[0] = 27
		sample.begin(pose, 3 if i == 0 else 1, i == 2)
		ok = ok and sample.dirty
		for j in 3:
			var done := sample.accept("A")
			ok = ok and done == (j == 2)
		ok = ok and sample.readbacks == 3
	# GPU staging exhaustion cannot loop forever or return an old frame.
	sample.begin(pose, 1, true)
	for i in 3:
		var retry := sample.retry_empty()
		ok = ok and retry == (i < 2)
	sample.dirty = true
	sample.begin(pose, 1, true)
	for i in 12:
		var done := sample.accept(str(i))
		ok = ok and done == (i == 11)
	ok = ok and sample.readbacks == 12 and sample.unstable and sample.dirty
	if not ok:
		printerr("FAIL: false pair, hot request, changed settings, failed GPU transfer or cap")
		quit(1)
		return
	print("PASS: three matching reads, one hot; cap 12; empty image retries bounded")
	quit(0)
