//! Every shader program of this game (a child of [`crate::census`], whose BNSH walk and list it uses): the list the
//! census makes for upstream's game, from where this game keeps its shaders. Its code title's romfs is empty and its
//! files are a data title's (`aoc/<title id>/romfs`); each `.cmp` there is a u32 size, then an LZ4 frame
//! ([`super::super::kirby::unwrap`]). The stages are found in:
//!
//! ```text
//! gfx/**/*.bfres.cmp   the models: their materials' shaders, a BNSH each (about 44500 programs)
//! ptcl/**/*.ptcl.cmp   the particle sets, BNSHs inside (about 8600)
//! lyt/**/*.arc.cmp     the layouts and wipes: SARCs, a BNSH in some of their files (about 1000)
//! lyt/**/*.arc.cmpbin  the same wrapper and contents, including programs found only here
//! shader/**/*.bfsha    the screen passes: an FSHA, a BNSH inside (46)
//! ndsr/*.ndsr          a network (NDSR) in another layout than upstream's: [`ndsr_programs`] (3 graphics, 30 compute)
//! image.bin            the executable's own three BNSHs: the layouts' common programs (58), which no file holds
//! ```
//!
//! The list is upstream's (`HKSEED01`, [`Census::bytes`]), which gpu/vk/vk_shader.cpp seed_open reads.

use super::{Census, FileFound, Found, Got, Short, bnsh_all, control_at, sarc_files, stage, walk_order};
use crate::cache::Cache;
use crate::kirby::unwrap;
use crate::romfs::{Folder, Romfs};
use build_core::key::Key;
use build_core::report::Reporter;
use build_core::{Result, fsx};
use std::collections::{HashMap, HashSet};
use std::path::Path;
use std::sync::Mutex;
use std::sync::atomic::{AtomicUsize, Ordering};

/// The data romfs's folders the census reads.
pub const READS: [&str; 5] = ["gfx", "lyt", "ptcl", "shader", "ndsr"];
/// The files there that hold shaders.
pub const SUFFIXES: [&str; 6] = [".bfres.cmp", ".ptcl.cmp", ".arc.cmp", ".arc.cmpbin", ".bfsha", ".ndsr"];
/// The recipe of the list ([`crate::cache`]): another makes it again.
const RECIPE: &str = "kirby census 2";

/// This game's NDSR: u16 +0x0e the item count, the items from +0x10 (upstream's: u32 +0x0c, from +0x14), each {u32
/// offset from the NDSR, u32 bytes << 4 | type}, typed as upstream's: 0 / 3 / 6 a vertex / fragment / compute control
/// section, the item after each (1 / 4 / 7) its code; a vertex and the fragments after it are a program, a compute
/// stage is one alone (in the order they come: a compute stage between a vertex and its fragment comes first).
fn ndsr_programs(data: &[u8], out: &mut Found) -> Got<()> {
    let n = usize::from(u16::from_le_bytes(data.get(0x0e..0x10).ok_or(Short)?.try_into().expect("2 bytes")));
    let table = data.get(0x10..0x10 + 8 * n).ok_or(Short)?;
    let items: Vec<(usize, u32)> = table
        .chunks(8)
        .map(|i| {
            let w = |k: usize| u32::from_le_bytes(i[k..k + 4].try_into().expect("4 bytes"));
            (w(0) as usize, w(4))
        })
        .collect();
    let mut graphics: Vec<u32> = Vec::new();
    for pair in items.windows(2) {
        let ((c, ct), (x, xt)) = (pair[0], pair[1]);
        if ![0, 3, 6].contains(&(ct & 15)) || xt & 15 != (ct & 15) + 1 {
            continue;
        }
        let Some((control, end)) = control_at(data, c) else { continue };
        let Some(code) = x.checked_add(end).and_then(|e| data.get(x..e)) else { continue };
        let id = out.stage((c, 0xd8, x, end), || stage(control, code));
        match ct & 15 {
            6 => out.programs.push(vec![id]),
            0 => {
                if !graphics.is_empty() {
                    out.programs.push(std::mem::take(&mut graphics));
                }
                graphics.push(id);
            }
            _ if !graphics.is_empty() => graphics.push(id),
            _ => {}
        }
    }
    if !graphics.is_empty() {
        out.programs.push(graphics);
    }
    Ok(())
}

/// One container's programs, all of them or none, into `out` (as upstream's `programs_in`, with this game's NDSR).
fn programs_in(data: &[u8], out: &mut Found) -> Got<()> {
    let mut mine = Found { container: out.container, ..Found::default() };
    if data.starts_with(b"NDSR") {
        ndsr_programs(data, &mut mine)?;
    } else {
        bnsh_all(data, &mut mine)?;
    }
    let first = out.stages.len() as u32;
    out.stages.extend(mine.stages);
    out.programs.extend(mine.programs.into_iter().map(|p| p.into_iter().map(|i| i + first).collect()));
    out.container = mine.container + 1;
    Ok(())
}

/// The containers of a file: itself, or each file when it is a SARC (a file of it may be a .cmp, unwrapped), each
/// handed to `f`. Stops at the first that does not unwrap.
fn blobs(data: &[u8], depth: usize, f: &mut dyn FnMut(&[u8])) -> std::result::Result<(), String> {
    if !data.starts_with(b"SARC") {
        f(data);
        return Ok(());
    }
    if depth >= 3 {
        return Err("SARCs nested too deep".to_string());
    }
    for inner in sarc_files(data).map_err(|_| "a SARC cut short".to_string())? {
        blobs(&unwrap(inner)?, depth + 1, f)?;
    }
    Ok(())
}

/// One file's programs and what of it was skipped (`name`: what to call it).
fn file_programs(name: &str, data: std::result::Result<Vec<u8>, String>) -> FileFound {
    let (mut found, mut skipped) = (Found::default(), Vec::new());
    let data = match data.and_then(|d| unwrap(&d)) {
        Ok(d) => d,
        Err(e) => return (found, vec![format!("{name} skipped: {e}")]),
    };
    let mut k = 0;
    let walked = blobs(&data, 0, &mut |blob| {
        if programs_in(blob, &mut found).is_err() {
            skipped.push(format!("{name}: container {k} skipped"));
        }
        k += 1;
    });
    if let Err(e) = walked {
        skipped.push(format!("{name}: {e}"));
    }
    (found, skipped)
}

/// The files the census reads, in its order: each folder of [`READS`] walked by name, a folder's files before its
/// folders, the files of [`SUFFIXES`].
pub fn files(romfs: &dyn Romfs) -> Result<Vec<String>> {
    let mut out = Vec::new();
    for folder in READS {
        let mut files: Vec<String> =
            romfs.files_under(folder)?.into_iter().filter(|f| SUFFIXES.iter().any(|s| f.ends_with(s))).collect();
        files.sort_by(|a, b| walk_order(a, b));
        out.extend(files);
    }
    Ok(out)
}

/// The census of the data romfs (and the executable's image, after its files), its files read by `jobs` workers.
pub fn census(romfs: &dyn Romfs, image: Option<&Path>, jobs: usize) -> Result<Census> {
    let mut paths: Vec<Option<String>> = files(romfs)?.into_iter().map(Some).collect();
    if image.is_some() {
        paths.push(None);
    }
    let results: Vec<Mutex<Option<FileFound>>> = paths.iter().map(|_| Mutex::new(None)).collect();
    let next = AtomicUsize::new(0);
    std::thread::scope(|s| {
        for _ in 0..jobs.clamp(1, paths.len().max(1)) {
            s.spawn(|| {
                loop {
                    let i = next.fetch_add(1, Ordering::SeqCst);
                    let Some(path) = paths.get(i) else { break };
                    let got = match (path, image) {
                        (Some(rel), _) => file_programs(rel, romfs.read(rel).map_err(|e| e.to_string())),
                        (None, Some(image)) => {
                            file_programs("image.bin", std::fs::read(image).map_err(|e| e.to_string()))
                        }
                        (None, None) => (Found::default(), Vec::new()),
                    };
                    *results[i].lock().unwrap_or_else(|p| p.into_inner()) = Some(got);
                }
            });
        }
    });
    let mut out = Census::default();
    let mut index: HashMap<u64, u32> = HashMap::new();
    let mut seen: HashSet<Vec<u32>> = HashSet::new();
    for slot in results {
        let (found, skipped) = slot.into_inner().unwrap_or_else(|p| p.into_inner()).unwrap_or_default();
        out.skipped.extend(skipped);
        // (as upstream's census: each stage hashed the first time a program names it, the list's order theirs)
        let mut global: Vec<Option<u32>> = vec![None; found.stages.len()];
        let mut stages: Vec<Option<super::Stage>> = found.stages.into_iter().map(Some).collect();
        for local in found.programs {
            let mut ids = Vec::with_capacity(local.len());
            for l in local {
                let l = l as usize;
                if let Some(id) = global[l] {
                    ids.push(id);
                    continue;
                }
                let (stage, mut control, mut code) = stages[l].take().expect("a stage named once");
                let end = u32::from_le_bytes(control[0x44..0x48].try_into().expect("a control section")) as usize;
                control.truncate(0xd8);
                if end <= code.len() {
                    code.truncate(end);
                }
                let mut h = sha1_smol::Sha1::new();
                h.update(&control);
                h.update(&code);
                let key = u64::from_le_bytes(h.digest().bytes()[..8].try_into().expect("8 bytes"));
                let id = *index.entry(key).or_insert_with(|| {
                    out.stages.push((key, stage, control, code));
                    (out.stages.len() - 1) as u32
                });
                global[l] = Some(id);
                ids.push(id);
            }
            ids.sort_unstable();
            ids.dedup();
            if seen.insert(ids.clone()) {
                out.programs.push(ids);
            }
        }
    }
    Ok(out)
}

/// The shader list (`<into>/inhale_shaders.bin`) of the data romfs in `data` and the image `image`, made again only
/// when a file it reads changed (`work`: the work folder, whose `assets/` caches it).
pub fn shader_list(data: &Path, image: &Path, into: &Path, work: &Path, jobs: usize, r: &Reporter) -> Result<()> {
    let romfs = Folder::new(data)?;
    let cache = Cache::open(&work.join("assets"));
    let mut key = Key::new();
    key.text("recipe", RECIPE);
    let files = files(&romfs)?;
    for rel in &files {
        // (by the memo of each file's hash: a data romfs of 9 GB is not read again for the key)
        let mut p = data.to_path_buf();
        p.extend(rel.split('/'));
        cache.key_file(&mut key, rel, &p)?;
    }
    cache.key_file(&mut key, "image.bin", image)?;
    let out = into.join(super::FILE);
    if cache.fresh("kirby-census", &key) {
        r.log("the shader list is the one made from the same files: kept");
        return cache.save();
    }
    cache.forget("kirby-census")?;
    let c = census(&romfs, Some(image), jobs)?;
    for s in &c.skipped {
        r.log(format!("shader list: {s}"));
    }
    fsx::write_atomic(&out, &c.bytes())?;
    cache.record("kirby-census", &key, std::slice::from_ref(&out))?;
    r.log(format!(
        "the shader list: {} programs from {} stages, {} files read",
        c.programs.len(),
        c.stages.len(),
        files.len() + 1
    ));
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::kirby::wrap_stored;
    use crate::romfs::tests::Memory;

    const CONTROL: usize = 0xd8;

    /// A control section of `stage` sizing a code area of `end` bytes, `salt` where a real one has its hash.
    fn control(stage: u16, end: u32, salt: u8) -> Vec<u8> {
        let mut c = vec![0u8; CONTROL];
        c[..4].copy_from_slice(&[0x34, 0x12, 0x76, 0x98]);
        c[0x38..0x3c].copy_from_slice(&end.to_le_bytes());
        c[0x40..0x44].copy_from_slice(&end.to_le_bytes());
        c[0x44..0x48].copy_from_slice(&end.to_le_bytes());
        c[0x56..0x58].copy_from_slice(&stage.to_le_bytes());
        c[0x20] = salt;
        c
    }

    fn code(seed: u8, end: usize) -> Vec<u8> {
        (0..end).map(|i| (usize::from(seed) * 7 + i) as u8).collect()
    }

    fn put(d: &mut [u8], at: usize, v: &[u8]) {
        d[at..at + v.len()].copy_from_slice(v);
    }

    /// A BNSH whose variations are the programs, each [(slot, stage, seed)].
    fn bnsh(programs: &[&[(usize, u16, u8)]]) -> Vec<u8> {
        let count = programs.len();
        let variations = 0x100;
        let progs = variations + 64 * count;
        let records = progs + 80 * count;
        let stages: usize = programs.iter().map(|p| p.len()).sum();
        let blobs = records + 32 * stages;
        let mut d = vec![0u8; blobs + stages * (CONTROL + 0x100)];
        put(&mut d, 0, b"BNSH");
        put(&mut d, 12, &[0xff, 0xfe]);
        put(&mut d, 96, b"grsc");
        put(&mut d, 124, &(count as u32).to_le_bytes());
        put(&mut d, 128, &(variations as u64).to_le_bytes());
        let mut k = 0;
        for (i, p) in programs.iter().enumerate() {
            put(&mut d, variations + 64 * i + 16, &((progs + 80 * i) as u64).to_le_bytes());
            for &(slot, stage, seed) in *p {
                let (rec, ctl) = (records + 32 * k, blobs + (CONTROL + 0x100) * k);
                put(&mut d, progs + 80 * i + slot, &(rec as u64).to_le_bytes());
                put(&mut d, rec + 8, &(ctl as u64).to_le_bytes());
                put(&mut d, rec + 16, &((ctl + CONTROL) as u64).to_le_bytes());
                put(&mut d, rec + 24, &0x100u32.to_le_bytes());
                put(&mut d, rec + 28, &(CONTROL as u32).to_le_bytes());
                put(&mut d, ctl, &control(stage, 0x100, seed));
                put(&mut d, ctl + CONTROL, &code(seed, 0x100));
                k += 1;
            }
        }
        let n = d.len() as u32;
        put(&mut d, 28, &n.to_le_bytes());
        d
    }

    /// A SARC of the files' bytes.
    fn sarc(files: &[Vec<u8>]) -> Vec<u8> {
        let start = 0x20 + 16 * files.len();
        let mut d = vec![0u8; start];
        put(&mut d, 0, b"SARC");
        put(&mut d, 0x0c, &(start as u32).to_le_bytes());
        put(&mut d, 0x1a, &(files.len() as u16).to_le_bytes());
        let mut at = 0u32;
        for (k, f) in files.iter().enumerate() {
            put(&mut d, 0x28 + 16 * k, &at.to_le_bytes());
            put(&mut d, 0x2c + 16 * k, &(at + f.len() as u32).to_le_bytes());
            at += f.len() as u32;
        }
        for f in files {
            d.extend_from_slice(f);
        }
        d
    }

    /// This game's NDSR: a vertex and fragment program, an item of another type, then a compute one.
    fn ndsr() -> Vec<u8> {
        let items = [(0x400u32, 0u32), (0x500, 1), (0x600, 3), (0x700, 4), (0, 9), (0x800, 6), (0x900, 7)];
        let mut d = vec![0u8; 0xa00];
        put(&mut d, 0, b"NDSR");
        put(&mut d, 0x0e, &(items.len() as u16).to_le_bytes());
        for (i, &(off, t)) in items.iter().enumerate() {
            let bytes = if [0, 3, 6].contains(&t) { CONTROL as u32 } else { 0x100 };
            put(&mut d, 0x10 + 8 * i, &off.to_le_bytes());
            put(&mut d, 0x14 + 8 * i, &(bytes << 4 | t).to_le_bytes());
        }
        for (off, stage, seed) in [(0x400, 0, 40), (0x600, 1, 41), (0x800, 5, 42)] {
            put(&mut d, off, &control(stage, 0x100, seed));
            put(&mut d, off + 0x100, &code(seed, 0x100));
        }
        d
    }

    const VS_FS: &[(usize, u16, u8)] = &[(8, 0, 1), (40, 1, 2)];

    /// A data romfs: a model (two programs, one of them the bfsha's too), a layout SARC with a .cmp in it, a .bfsha,
    /// the NDSR, and a stream that holds a BNSH but is no file the census reads; and the image.
    fn romfs(image: &Path) -> Memory {
        let mut model = b"FRES".to_vec();
        model.extend_from_slice(&[0; 60]);
        model.extend(bnsh(&[VS_FS, &[(8, 0, 3), (40, 1, 4)]]));
        let mut bfsha = b"FSHA".to_vec();
        bfsha.extend_from_slice(&[0; 0xffc]);
        bfsha.extend(bnsh(&[VS_FS, &[(48, 5, 7)]]));
        let mut im = vec![0u8; 0x1000];
        im.extend(bnsh(&[&[(8, 0, 10), (40, 1, 11)]]));
        im.extend_from_slice(&[0; 0x100]);
        std::fs::write(image, im).unwrap();
        Memory::default()
            .with("gfx/Actor/a.bfres.cmp", wrap_stored(&model))
            .with(
                "lyt/Menu/Parts.arc.cmp",
                wrap_stored(&sarc(&[b"timg".to_vec(), wrap_stored(&bnsh(&[&[(8, 0, 5), (40, 1, 6)]]))])),
            )
            .with("shader/Copy/Copy.bfsha", bfsha)
            .with("ndsr/lower_left.ndsr", ndsr())
            .with("snd/a.bfstm", bnsh(&[&[(8, 0, 8), (40, 1, 9)]]))
    }

    fn scratch(name: &str) -> std::path::PathBuf {
        let d = std::env::temp_dir().join(format!("kirby-census-{name}-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn the_programs_of_every_file_it_reads() {
        let d = scratch("programs");
        let c = census(&romfs(&d.join("image.bin")), Some(&d.join("image.bin")), 3).unwrap();
        assert!(c.skipped.is_empty(), "{:?}", c.skipped);
        // (the bfsha's vertex and fragment program is the model's first: one program; the bfstm is not read)
        let mut seeds: Vec<Vec<(u16, u8)>> = c
            .programs
            .iter()
            .map(|p| {
                let mut s: Vec<(u16, u8)> =
                    p.iter().map(|&i| (c.stages[i as usize].1, c.stages[i as usize].2[0x20])).collect();
                s.sort();
                s
            })
            .collect();
        seeds.sort();
        assert_eq!(
            seeds,
            vec![
                vec![(0, 1), (1, 2)],
                vec![(0, 3), (1, 4)],
                vec![(0, 5), (1, 6)],
                vec![(0, 10), (1, 11)],
                vec![(0, 40), (1, 41)],
                vec![(5, 7)],
                vec![(5, 42)],
            ]
        );
        assert_eq!(c.stages.len(), 12);
        // (the order is the walk's: gfx, lyt, ptcl, shader, ndsr, then the image; the NDSR's compute stage comes before
        // the vertex and fragment program it follows, as the Python had it)
        let first: Vec<u8> = c.programs.iter().map(|p| c.stages[p[0] as usize].2[0x20]).collect();
        assert_eq!(first, vec![1, 3, 5, 7, 42, 40, 10]);
        std::fs::remove_dir_all(d).unwrap();
    }

    #[test]
    fn layout_cmpbin_archives_contribute_their_unique_programs() {
        let archive = sarc(&[wrap_stored(&bnsh(&[VS_FS, &[(8, 0, 1), (40, 1, 3)]]))]);
        let romfs = Memory::default()
            .with("lyt/Menu/Parts.arc.cmp", wrap_stored(&sarc(&[bnsh(&[VS_FS])])))
            .with("lyt/Wipe/Body.arc.cmpbin", wrap_stored(&archive))
            .with("lyt/Other.cmpbin", wrap_stored(&bnsh(&[&[(48, 5, 4)]])));
        let c = census(&romfs, None, 2).unwrap();
        assert!(c.skipped.is_empty());
        assert_eq!(c.programs.len(), 2, "missing the program unique to the .arc.cmpbin");
        assert_eq!(c.stages.len(), 3);
        assert!(c.stages.iter().any(|(_, stage, control, _)| *stage == 1 && control[0x20] == 3));
    }

    #[test]
    fn each_stage_is_the_bytes_the_game_hands_the_gpu() {
        let d = scratch("stages");
        let c = census(&romfs(&d.join("image.bin")), Some(&d.join("image.bin")), 1).unwrap();
        for (_, st, ctl, cd) in &c.stages {
            assert_eq!(ctl.len(), CONTROL);
            assert_eq!(ctl[..4], [0x34, 0x12, 0x76, 0x98]);
            assert_eq!(*st, u16::from_le_bytes([ctl[0x56], ctl[0x57]]));
            assert_eq!(*cd, code(ctl[0x20], 0x100));
        }
        std::fs::remove_dir_all(d).unwrap();
    }

    #[test]
    fn a_file_that_does_not_unwrap_is_said_and_the_rest_are_read() {
        let d = scratch("skip");
        let mut bad = wrap_stored(&bnsh(&[VS_FS]));
        bad[0] ^= 1; // (its size another)
        let romfs = romfs(&d.join("image.bin")).with("gfx/Actor/b.bfres.cmp", bad);
        let c = census(&romfs, None, 2).unwrap();
        assert_eq!(c.skipped.len(), 1);
        assert!(c.skipped[0].starts_with("gfx/Actor/b.bfres.cmp skipped: a .cmp of"), "{}", c.skipped[0]);
        assert_eq!(c.programs.len(), 6);
        std::fs::remove_dir_all(d).unwrap();
    }

    #[test]
    fn the_list_is_kept_while_its_files_are_and_made_again_when_one_changes() {
        let d = scratch("list");
        let (data, into, work) = (d.join("romfs"), d.join("finish"), d.join("work"));
        let memory = romfs(&d.join("image.bin"));
        for (rel, bytes) in &memory.0 {
            let p = data.join(rel);
            std::fs::create_dir_all(p.parent().unwrap()).unwrap();
            std::fs::write(p, bytes).unwrap();
        }
        let log = std::sync::Arc::new(Mutex::new(Vec::<u8>::new()));
        struct Sink(std::sync::Arc<Mutex<Vec<u8>>>);
        impl std::io::Write for Sink {
            fn write(&mut self, b: &[u8]) -> std::io::Result<usize> {
                self.0.lock().unwrap().extend_from_slice(b);
                Ok(b.len())
            }
            fn flush(&mut self) -> std::io::Result<()> {
                Ok(())
            }
        }
        let r = Reporter::to(build_core::report::Format::Text, Box::new(Sink(log.clone())));
        let text = || String::from_utf8_lossy(&log.lock().unwrap()).into_owned();
        shader_list(&data, &d.join("image.bin"), &into, &work, 2, &r).unwrap();
        let made = std::fs::read(into.join(super::super::FILE)).unwrap();
        assert!(made.starts_with(b"HKSEED01"));
        assert_eq!(u32::from_le_bytes(made[8..12].try_into().unwrap()), 7);
        assert!(text().contains("the shader list: 7 programs from 12 stages"), "{}", text());
        shader_list(&data, &d.join("image.bin"), &into, &work, 2, &r).unwrap();
        assert!(text().contains("kept"), "{}", text());
        std::fs::write(data.join("ndsr/lower_left.ndsr"), b"NDSR").unwrap(); // (one file another: its programs gone)
        shader_list(&data, &d.join("image.bin"), &into, &work, 2, &r).unwrap();
        assert!(text().contains("the shader list: 5 programs"), "{}", text());
        std::fs::remove_dir_all(d).unwrap();
    }
}
