extends SceneTree

const View = preload("res://exterior_view.gd")


func _initialize() -> void:
	# _load_objects adds this value to translation Z. A low foot needs a positive
	# delta; a high foot needs a negative one. This also checks the tolerance edge.
	if View._ground_contact_offset(840.0, 856.0, View.FO4_LAND_CONTACT_TOLERANCE_BU) != 16.0 \
			or View._ground_contact_offset(928.0, 856.0, View.FO4_LAND_CONTACT_TOLERANCE_BU) != -72.0:
		_fail("ground contact delta must actually bring the foot to terrain height")
		return
	# Actual minimum mesh Z and sample from Fallout4.esm:001C44E7 (VineHanging03).
	# Applying the former rule to this would push the vine up another 384 BU.
	if not is_nan(View._ground_contact_offset(1241.902954, 857.407585, View.FO4_LAND_CONTACT_TOLERANCE_BU)) \
			or not is_nan(View._ground_contact_offset(856.0, NAN, View.FO4_LAND_CONTACT_TOLERANCE_BU)) \
			or not is_nan(View._ground_contact_offset(400.0, 856.0, View.FO4_LAND_CONTACT_TOLERANCE_BU)):
		_fail("out-of-band or missing terrain is not a valid FO4 ground contact")
		return
	if View._ground_contact_offset(21.125, 21.5, 0.75) != 0.375 \
			or View._ground_contact_offset(22.25, 21.5, 0.75) != -0.75 \
			or not is_nan(View._ground_contact_offset(33.948098, 18.526005, 0.75)) \
			or not is_nan(View._ground_contact_offset(-0.25, NAN, 0.75)):
		_fail("Starfield corrects near contact, preserves raised fixtures and rejects absent terrain")
		return
	if View._skyrim_ground_lift(-16.0, -8.0) != 8.0 \
			or not is_nan(View._skyrim_ground_lift(12.0, -8.0)) \
			or not is_nan(View._skyrim_ground_lift(12.0, NAN)) \
			or not is_nan(View._skyrim_ground_lift(-8.254852, -113.234375)):
		_fail("TES5 must only lift buried placements, never offset a barrel already above LAND")
		return
	print("PASS TES5 lift-only, signed FO4 LAND and Starfield BTD contact, hanging placements, and missing terrain")
	quit()


func _fail(message: String) -> void:
	printerr(message)
	quit(1)
