"""Check that this Python can run the recomp's setup: Python 3.12 to 3.15, 64-bit (x64).

README step 1 runs it with the project's .venv Python before installing the packages. Some of requirements.txt's
packages come ready-made only for some Pythons, and with any other one pip tries to compile them, which fails: a 32-bit
or ARM64 Python stops with errors such as "Building wheel for capstone did not run successfully", and a Python newer
than the ones the packages were made for fails the same way, on NumPy for example. A free-threaded Python has no
ready-made OpenCV.

OLDEST and NEWEST go with requirements.txt's versions and the README's step 1: change them together.
"""
import sys
import sysconfig

OLDEST, NEWEST = (3, 12), (3, 15)
NEEDS = 'setup needs Python 3.12 to 3.15'

FIX = ('Delete the .venv folder in the project, then run step 1 again from its "py" line, with "py -3.15", or with the '
       'number of an older one you have, down to "py -3.12" ("py -0p" lists your Pythons). To get Python 3.15, choose '
       'the "Windows installer (64-bit)" of its newest release at https://www.python.org/downloads/windows/')


def main():
    version = '.'.join(map(str, sys.version_info[:3]))
    platform = sysconfig.get_platform()
    problem = None
    if sys.version_info[:2] < OLDEST:
        problem = f'Python {version} is too old: {NEEDS}.'
    elif sys.version_info[:2] > NEWEST:
        problem = (f'Python {version} is too new: {NEEDS}, because some of the packages it installs are not ready for '
                   'newer versions yet.')
    elif platform.startswith('win') and platform != 'win-amd64':
        kind = {'win32': '32-bit', 'win-arm64': 'ARM64'}.get(platform, platform)
        problem = (f'This Python ({version}, {kind}) cannot install the packages setup needs: it needs the 64-bit (x64) '
                   'Python.')
    elif sysconfig.get_config_var('Py_GIL_DISABLED'):
        problem = (f'This Python ({version}, free-threaded) cannot install the packages setup needs: it needs the '
                   'standard Python.')
    if problem:
        print(problem)
        print(FIX)
        if platform == 'win-arm64':
            print('On a Windows on ARM PC, choose the 64-bit (x64) installer, not the ARM64 one.')
        return 1
    print(f'Python {version}, {"64-bit" if sys.maxsize > 2**32 else "32-bit"}: ready.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
