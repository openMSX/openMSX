spdx_licenses.json
  Download of the official SPDX license list

omsx_license_scan.py
  Scanner that reads each tracked source file, finds license notices and SPDX
  tags, and writes the CSV.
  Run: python3 /tmp/omsx_license_scan.py <repo> <out.csv>

omsx_spdx_tag.py
  Script that inserts the SPDX line into the files. It reads the CSV and only
  changes rows that are needs_review=no, have no tag yet, are proposed
  GPL-2.0-or-later and are outside src/3rdparty/. It skips files that already
  have a tag. Without an explicit --apply it only reports what it would change.
