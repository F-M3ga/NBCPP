NBCPP - Other physics mods (folder NBCPP\Yield)

Put one .ini file per mod here. NBCPP then writes nothing (no CBPC, collision or SMP values) for the body parts
that mod takes over. NBCPP never changes the other mod. The menu page "Other Physics Mods" makes these files for you.

  [Yield]
  Mod = Name of the other mod
  Regions = Breasts, Butt, Belly        ; body part names from NBCPP (all = every part)
  WhenDll = TheirPlugin.dll             ; optional: only while this SKSE plugin is loaded
  WhenPlugin = TheirMod.esp             ; optional: only while this plugin is active
  Enabled = true

Mod authors can also send an SKSE message to "NBCPP" (no dependency needed):
  type 0x4E424359 ('NBCY')  data = "Breasts,Butt" (zero terminated)  -> NBCPP steps aside for those parts
  type 0x4E424352 ('NBCR')                                         -> NBCPP takes them back
Turn all of it off: NBCPP/Settings.ini  [OtherPhysicsMods]  StepAside = false
