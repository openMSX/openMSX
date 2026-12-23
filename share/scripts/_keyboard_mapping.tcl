namespace eval keyboard_mapping {

# Keyboard mapping sets: files with a key mapping (a dict like the
# kbd_key_mapping_<family> setting), e.g. for one game. A loaded set is the
# value of the kbd_key_mapping_set_<family> setting: its entries replace the
# ones of the family mapping for the same keys, until it's unloaded.

set_help_text keyboard_mapping \
{Load, unload, save and delete keyboard mapping sets.
A set is a key mapping like the family mapping (the kbd_key_mapping_<family>
setting, e.g. kbd_key_mapping_msx, which has a default value that you can
customize), but only with the keys it changes. A loaded set replaces the
entries of the family mapping for these keys (a key without host inputs in the
set is switched off); unloading it brings the family mapping back.
A loaded set stays loaded when switching to another machine of the same family
(it's loaded from its file again, so save changes first).

keyboard_mapping load <name>   load the set with this name
keyboard_mapping unload        unload the loaded set
keyboard_mapping save ?<name>? save the loaded set (by default under its own name)
keyboard_mapping new <name>    start a new, empty set with this name
keyboard_mapping delete <name> delete the set with this name (if it's loaded,
                               it's unloaded too)
keyboard_mapping list          list the available sets
keyboard_mapping loaded        the name of the loaded set (empty if none)

The sets are stored in the keyboard_mappings directory of the openMSX user
directory, as <name>.kbm. The loaded set itself is in the
kbd_key_mapping_set_<family> setting, e.g. to change it from the console.}

# family -> name of the loaded set
variable loaded [dict create]
variable machine_switch_id 0

proc directory {} {
	return [file normalize $::env(OPENMSX_USER_DATA)/../keyboard_mappings]
}

# The computer family of the current machine (msx, svi or sega), or an error
# for a machine without a keyboard.
proc family {} {
	foreach family {msx svi sega} {
		if {"kbd_key_mapping_set_$family" in [openmsx_info setting]} {
			return $family
		}
	}
	error "This machine has no keyboard mapping."
}

proc file_name {name} {
	if {$name eq "" || [string first / $name] >= 0 || [string first \\ $name] >= 0} {
		error "Invalid name for a keyboard mapping set: \"$name\""
	}
	return ${name}.kbm
}

proc find_file {name} {
	set fullname [file join [directory] [file_name $name]]
	if {![file exists $fullname]} {
		error "No keyboard mapping set with name \"$name\""
	}
	return $fullname
}

proc set_setting {value} {
	set ::kbd_key_mapping_set_[family] $value
}

proc load_set {name} {
	variable loaded
	set family [family]
	set fullname [find_file $name]
	if {[catch {
		set f [open $fullname {RDONLY}]
		set mapping [string trim [read $f]]
		close $f
	} errorText]} {
		error "Failed to load $fullname: $errorText"
	}
	if {[catch {set_setting $mapping} errorText]} {
		# (without the "can't set ..." of the setting's variables)
		regsub -all {can't set "[^"]*": } $errorText {} errorText
		error "Invalid keyboard mapping set in $fullname: $errorText"
	}
	dict set loaded $family $name
	watch_machine_switch
	return "Loaded keyboard mapping set \"$name\""
}

proc unload_set {} {
	variable loaded
	set family [family]
	set_setting {}
	dict unset loaded $family
	return ""
}

proc new_set {name} {
	variable loaded
	file_name $name ;# check the name
	set family [family]
	set_setting {}
	dict set loaded $family $name
	watch_machine_switch
	return ""
}

proc save_set {{name ""}} {
	variable loaded
	set family [family]
	if {$name eq ""} {
		if {![dict exists $loaded $family]} {
			error "No keyboard mapping set loaded: give a name"
		}
		set name [dict get $loaded $family]
	}
	file mkdir [directory]
	set fullname [file join [directory] [file_name $name]]
	if {[catch {
		set f [open $fullname {WRONLY TRUNC CREAT}]
		puts $f [set ::kbd_key_mapping_set_$family]
		close $f
	} errorText]} {
		error "Failed to save to $fullname: $errorText"
	}
	dict set loaded $family $name
	watch_machine_switch
	return "Saved keyboard mapping set to $fullname"
}

proc delete_set {name} {
	set fullname [find_file $name]
	if {[catch {file delete -- $fullname} errorText]} {
		error "Failed to delete $fullname: $errorText"
	}
	# a deleted set that's loaded is also unloaded
	if {[loaded_set] eq $name} {
		unload_set
	}
	return "Deleted keyboard mapping set \"$name\""
}

proc list_sets {} {
	set result [list]
	foreach f [glob -tails -directory [directory] -type f -nocomplain *.kbm] {
		lappend result [file rootname $f]
	}
	return [lsort $result]
}

proc loaded_set {} {
	variable loaded
	if {[catch {family} family]} {return ""}
	if {[dict exists $loaded $family]} {return [dict get $loaded $family]}
	return ""
}

# A new machine starts without a loaded set: load it again from its file.
proc watch_machine_switch {} {
	variable machine_switch_id
	after cancel $machine_switch_id
	set machine_switch_id [after machine_switch [namespace code machine_switched]]
}
proc machine_switched {} {
	variable loaded
	watch_machine_switch
	if {[catch {family} family]} return
	if {![dict exists $loaded $family]} return
	set name [dict get $loaded $family]
	if {[catch {load_set $name} errorText]} {
		# e.g. a new set that was never saved
		dict unset loaded $family
		message "Keyboard mapping set \"$name\" not loaded again: $errorText" warning
	}
}

proc keyboard_mapping {subcmd args} {
	switch -- $subcmd {
		"load"   {load_set   {*}$args}
		"unload" {unload_set {*}$args}
		"save"   {save_set   {*}$args}
		"new"    {new_set    {*}$args}
		"delete" {delete_set {*}$args}
		"list"   {list_sets {*}$args}
		"loaded" {loaded_set {*}$args}
		default  {error "Invalid subcommand: $subcmd"}
	}
}

set_tabcompletion_proc keyboard_mapping [namespace code tab_keyboard_mapping]
proc tab_keyboard_mapping {args} {
	if {[llength $args] == 2} {
		return [list load unload save new delete list loaded]
	}
	if {[llength $args] == 3 && [lindex $args 1] in {load save delete}} {
		return [list_sets]
	}
	return [list]
}

namespace export keyboard_mapping

} ;# namespace keyboard_mapping

namespace import keyboard_mapping::*
