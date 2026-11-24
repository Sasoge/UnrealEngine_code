"""Install the editable distance profile and its controller in the sample city."""
import unreal

LEVEL = "/Game/CartoonStreet/Levels/Level_Day"
DIRECTORY = "/Game/CartoonStreet/Toon"
NAME = "DA_CityDistanceLOD"


def configure():
    level = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if not level.load_level(LEVEL):
        raise RuntimeError(f"Could not load {LEVEL}")

    controllers = [actor for actor in actors.get_all_level_actors()
                   if isinstance(actor, unreal.DeferredToonDistanceController)]
    if len(controllers) > 1:
        raise RuntimeError(f"Found multiple distance LOD controllers in {LEVEL}")

    path = f"{DIRECTORY}/{NAME}"
    profile = unreal.EditorAssetLibrary.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else None
    if profile is None:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property("data_asset_class", unreal.DeferredToonDistanceProfile)
        profile = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, DIRECTORY, unreal.DeferredToonDistanceProfile, factory)
        if not profile or not unreal.EditorAssetLibrary.save_loaded_asset(profile):
            raise RuntimeError(f"Could not create {path}")
    if not isinstance(profile, unreal.DeferredToonDistanceProfile):
        raise RuntimeError(f"{path} is not a distance LOD profile")

    changed = not controllers
    if controllers:
        actor = controllers[0]
    else:
        actor = actors.spawn_actor_from_class(unreal.DeferredToonDistanceController, unreal.Vector())
        actor.set_actor_label("Toon Distance LOD")
    component = actor.get_editor_property("distance_component")
    if component.get_editor_property("profile") is None:
        component.set_editor_property("profile", profile)
        changed = True
    if changed and not level.save_current_level():
        raise RuntimeError(f"Could not save {LEVEL}")
    unreal.log(f"Configured {actor.get_actor_label()} with {component.get_editor_property('profile').get_path_name()}")


configure()
