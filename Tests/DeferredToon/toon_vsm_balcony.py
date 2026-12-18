"""Install the static balcony fixture in the Level_Day_Kogecha editor world.
No level saves. Use apply(world, 0) to clear it. This changes VSM only.
"""
import unreal as ue

# First center (cm), pitch/yaw/roll (degrees), half dimensions, count, pitch (cm).
# BP_Building_56.SM_Balcony_02, split the front at the small spacing change.
ROWS = (
    '2780.94 -8902.5 775.4 0 0 0 2.88 2.45 49.8 4 19.474',
    '2859.296 -8902.5 775.4 0 0 0 2.88 2.45 49.8 19 19.474',
    '2761.01 -8914.24 775.4 0 -90 0 2.95 2.45 49.8 5 19.473',
    '3231.05 -8914.24 775.4 0 -90 0 2.95 2.45 49.8 5 19.473',
)


def apply(world, mode=1):
    if ue.GameplayStatics.get_current_level_name(world, True) != 'Level_Day_Kogecha':
        raise ValueError('Open Level_Day_Kogecha before enabling this static fixture')
    if mode not in (0, 1, 2, 3):
        raise ValueError('Expected 0 (clear), 1 (representative faces) 2 (no culling inside rows) or 3 (light-facing sample)')
    prefix = 'r.Toon.Structure.VSM'
    ue.SystemLibrary.execute_console_command(world, prefix + '.Row clear')
    if mode:
        for row in ROWS:
            ue.SystemLibrary.execute_console_command(world, prefix + '.Row ' + row)
    ue.SystemLibrary.execute_console_command(world, prefix + ' ' + str(mode))
    if ue.SystemLibrary.get_console_variable_int_value(prefix) != mode:
        raise RuntimeError('Toon VSM test mode not applied')


if __name__ == '__main__':
    apply(ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world())
