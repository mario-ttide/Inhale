//! (inhale) This fork's game's site callbacks in the host's C (`host/kirby_sites.c`): Kirby and the Forgotten Land,
//! build 395fc326, its sites `game/mods/kirby/sites.toml`. The core installs them (game-core's `kirby.rs`), as it does
//! [`crate::sites`]'s; they are declared here, not in `host/game_host.h`, so the generated [`crate::ffi`] stays
//! upstream's.

use core::ffi::c_int;

use crate::sites::CSiteFn;

#[cfg(not(feature = "fake"))]
unsafe extern "C" {
    fn kirby_site_far_never(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_far_always(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_wide_s9(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_wide_s8(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_wide_s0(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_wide_s1(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_wide_ui(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_wide_effects(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_fps_x0(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_fps_x8(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_fps_x10(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_fps_step(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_lod_shape(c: *mut crate::Ctx) -> c_int;
    fn kirby_site_lod_instanced(c: *mut crate::Ctx) -> c_int;
}

/// The stand-in host's callback for every site: nothing done.
#[cfg(feature = "fake")]
unsafe extern "C" fn none(_: *mut crate::Ctx) -> c_int {
    0
}

macro_rules! kirby_fns {
    ($($(#[$m:meta])* $name:ident => $c:ident;)*) => {$(
        $(#[$m])*
        #[allow(missing_docs)]
        #[must_use]
        pub fn $name() -> CSiteFn {
            #[cfg(not(feature = "fake"))]
            {
                $c
            }
            #[cfg(feature = "fake")]
            {
                none
            }
        }
    )*};
}

kirby_fns! {
    /// `kirby.farStepOne`: 0, an object past the first distance step kept near.
    far_never => kirby_site_far_never;
    /// `kirby.farNotPastOne` and `kirby.farNotPastTwo`: 1, the near object's branch taken.
    far_always => kirby_site_far_always;
    /// `kirby.wideBuilder`: the aspect in s9 at the picture's ratio (host/kirby_wide.c).
    wide_s9 => kirby_site_wide_s9;
    /// `kirby.wideBuilderOther`: the aspect in s8.
    wide_s8 => kirby_site_wide_s8;
    /// `kirby.wideFrame`: the aspect in s0.
    wide_s0 => kirby_site_wide_s0;
    /// `kirby.wideFrustum`: the aspect in s1.
    wide_s1 => kirby_site_wide_s1;
    /// `kirby.wideUi`: a 2D layer's projection rows in v0 and v1 at their 16:9 shape.
    wide_ui => kirby_site_wide_ui;
    /// `kirby.wideEffects`: the effect script's projection, in memory at x1, the same.
    wide_effects => kirby_site_wide_effects;
    fps_x0 => kirby_site_fps_x0;
    fps_x8 => kirby_site_fps_x8;
    fps_x10 => kirby_site_fps_x10;
    fps_step => kirby_site_fps_step;
    lod_shape => kirby_site_lod_shape;
    lod_instanced => kirby_site_lod_instanced;
}
