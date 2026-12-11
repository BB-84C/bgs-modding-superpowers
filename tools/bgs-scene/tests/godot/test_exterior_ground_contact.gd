extends SceneTree

const View = preload("res://exterior_view.gd")


func _initialize() -> void:
	# _load_objects adds this value to translation Z. A low foot needs a positive
	# delta; a high foot needs a negative one. This also checks the tolerance edge.
	if View._fo4_land_contact_offset(840.0, 856.0) != 16.0 \
			or View._fo4_land_contact_offset(928.0, 856.0) != -72.0:
		_fail("ground contact delta must actually bring the foot to terrain height")
		return
	# Actual minimum mesh Z and sample from Fallout4.esm:001C44E7 (VineHanging03).
	# Applying the former rule to this would push the vine up another 384 BU.
	if not is_nan(View._fo4_land_contact_offset(1241.902954, 857.407585)) \
			or not is_nan(View._fo4_land_contact_offset(856.0, NAN)) \
			or not is_nan(View._fo4_land_contact_offset(400.0, 856.0)):
		_fail("out-of-band or missing terrain is not a valid FO4 ground contact")
		return
	print("PASS signed FO4 LAND contact, hanging placements, and missing terrain")
	quit()


func _fail(message: String) -> void:
	printerr(message)
	quit(1)
