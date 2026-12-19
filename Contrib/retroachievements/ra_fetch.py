#!/usr/bin/env python3
"""Download RetroAchievements sets for MSX games, for openMSX.

For each game file (or each game file in a directory, recursively) this
computes the MD5 that RetroAchievements uses to recognise MSX games and
downloads the achievement set for it, if there is one. The sets are saved as
<md5>.json in the achievements folder of openMSX, where openMSX can load them
with 'achievements load'.

This only downloads; nothing is sent to RetroAchievements about your games or
your play. It does need a (free) RetroAchievements account: on the first run
it asks for your username and password, and keeps only the login token that
RetroAchievements returns.

Usage: ra_fetch.py [--dir DIR] FILE_OR_DIR...
"""

import argparse
import getpass
import gzip
import hashlib
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

SERVER = 'https://retroachievements.org/dorequest.php'
USER_AGENT = 'openMSX-ra_fetch/1.0'
GAME_EXTENSIONS = ('.rom', '.mx1', '.mx2', '.ri', '.dsk', '.cas')


def openmsx_dir():
	if 'OPENMSX_HOME' in os.environ:
		return Path(os.environ['OPENMSX_HOME'])
	if sys.platform == 'win32':
		return Path.home() / 'Documents' / 'openMSX'
	return Path.home() / '.openMSX'


def request(params):
	data = urllib.parse.urlencode(params).encode()
	req = urllib.request.Request(SERVER, data=data,
	                             headers={'User-Agent': USER_AGENT})
	with urllib.request.urlopen(req, timeout=30) as resp:
		return json.load(resp)


def login(login_file):
	"""Return (username, token), asking for the password the first time."""
	if login_file.is_file():
		user, token = login_file.read_text().split()[:2]
		return user, token
	user = input('RetroAchievements username: ')
	password = getpass.getpass('RetroAchievements password: ')
	reply = request({'r': 'login2', 'u': user, 'p': password})
	token = reply.get('Token')
	if not token:
		sys.exit(f'Login failed: {reply.get("Error", reply)}')
	login_file.parent.mkdir(parents=True, exist_ok=True)
	login_file.touch(mode=0o600)
	login_file.write_text(f'{user}\n{token}\n')
	print(f'Login token saved in {login_file}')
	return user, token


def game_images(path):
	"""Yield (name, data) for each game image in a file or directory.
	Like openMSX, look inside .gz and .zip files."""
	if path.is_dir():
		for sub in sorted(path.rglob('*')):
			if sub.is_file():
				yield from game_images(sub)
		return
	name = path.name.lower()
	if name.endswith('.zip'):
		with zipfile.ZipFile(path) as z:
			for info in z.infolist():
				if info.filename.lower().endswith(GAME_EXTENSIONS):
					yield f'{path} ({info.filename})', z.read(info)
	elif name.endswith('.gz') and name[:-3].endswith(GAME_EXTENSIONS):
		yield str(path), gzip.decompress(path.read_bytes())
	elif name.endswith(GAME_EXTENSIONS):
		yield str(path), path.read_bytes()


def main():
	default_dir = openmsx_dir() / 'share' / 'achievements'
	parser = argparse.ArgumentParser(
		description='Download RetroAchievements sets for MSX games, for openMSX.')
	parser.add_argument('paths', nargs='+', type=Path, metavar='FILE_OR_DIR',
	                    help='game files (rom, mx1, mx2, ri, dsk, cas; also in '
	                         'zip or gz) or directories with game files')
	parser.add_argument('--dir', type=Path, default=default_dir,
	                    help=f'where to save the sets (default: {default_dir})')
	parser.add_argument('--login-file', type=Path,
	                    default=openmsx_dir() / 'persistent' / 'achievements' / 'login.txt',
	                    help='where the login token is kept (default: %(default)s)')
	args = parser.parse_args()

	user, token = login(args.login_file)
	args.dir.mkdir(parents=True, exist_ok=True)
	found = 0
	for path in args.paths:
		if not path.exists():
			print(f'{path}: not found')
			continue
		for name, data in game_images(path):
			md5 = hashlib.md5(data).hexdigest()
			try:
				reply = request({'r': 'patch', 'u': user, 't': token, 'm': md5})
			except urllib.error.URLError as e:
				print(f'{name}: download failed: {e}')
				continue
			patch = reply.get('PatchData') if reply.get('Success') else None
			if not patch or not patch.get('ID'):
				print(f'{name}: no achievement set ({reply.get("Error", "unknown MD5")})')
				continue
			achievements = [a for a in patch.get('Achievements', [])
			                if a.get('ID') != 101000001]  # server's "Unknown Emulator" warning
			if not achievements:
				print(f'{name}: {patch.get("Title")}, no achievements yet')
				continue
			out = args.dir / f'{md5}.json'
			out.write_text(json.dumps(reply, indent=1, ensure_ascii=False), encoding='utf-8')
			print(f'{name}: {patch.get("Title")}, {len(achievements)} achievements -> {out}')
			found += 1
	print(f'{found} achievement set(s) downloaded')


if __name__ == '__main__':
	main()
