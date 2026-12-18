"""Run with 'py <path to this file>' in the Level_Day_Kogecha editor.

Installs the same 33 development bars as toon_vsm_balcony.py. No saves or
camera moves. Use apply(world, 0, 0) to clear both options and the rows.
"""
from pathlib import Path
import runpy

import unreal as ue


def apply(world, shading=1, vsm=3):
    if shading not in (0, 1, 2, 3) or vsm not in (0, 1, 2, 3):
        raise ValueError('Shading and VSM modes must each be between 0 and 3')
    fixture = runpy.run_path(str(Path(__file__).with_name('toon_vsm_balcony.py')))
    # The VSM fixture clears registration in mode zero. Retain the rows
    # when testing the diffuse approximation with native VSM.
    fixture['apply'](world, 1 if shading and not vsm else vsm)
    for key, value in [('VSM', vsm), ('Shading', shading)]:
        cmd = 'r.Toon.Structure.' + key
        ue.SystemLibrary.execute_console_command(world, f'{cmd} {value}')
        if ue.SystemLibrary.get_console_variable_int_value(cmd) != value:
            raise RuntimeError(f'Failed to set {cmd}')


if __name__ == '__main__':
    apply(ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world())
