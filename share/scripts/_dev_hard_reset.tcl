set_help_text dev_hard_reset \
{Power-cycle the MSX and reload ROM cartridges and floppy disk images from
their files, keeping the mapper types and IPS patches. Useful after rebuilding
an image. This restarts the running software.}

proc dev_hard_reset {} {
	# Collect and check all files before changing power or ejecting anything.
	set inserts [dict create]
	foreach slot [machine_info media] {
		if {![string match cart? $slot] && ![string match disk? $slot]} continue
		set media [machine_info media $slot]
		if {![dict exists $media type]} continue
		set type [dict get $media type]
		if {$type ni {rom file}} continue

		set filename [dict get $media target]
		set patches {}
		if {[dict exists $media patches]} {
			set patches [dict get $media patches]
		}
		foreach path [list $filename {*}$patches] {
			if {![file isfile $path] || ![file readable $path] || [file size $path] == 0} {
				error "Cannot reload missing, unreadable or empty file: $path"
			}
		}

		set args [list $filename]
		if {$type eq "rom"} {
			lappend args -romtype [dict get $media mappertype]
		}
		foreach patch $patches {
			lappend args -ips $patch
		}
		dict set inserts $slot $args
	}

	set ::power off
	try {
		# Drop all references to shared compressed images before reopening them.
		foreach slot [dict keys $inserts] {
			$slot eject
		}
		dict for {slot args} $inserts {
			$slot insert {*}$args
		}
	} finally {
		set ::power on
	}
}
