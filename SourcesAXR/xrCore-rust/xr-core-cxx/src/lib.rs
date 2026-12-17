#![allow(non_snake_case)]
use std::ffi::c_void;
use std::sync::atomic::{AtomicBool, Ordering};
use xr_core::net_packet::XrNetPacket;
use xr_core::timer::TimerState;

#[cxx::bridge(namespace = "xr_rust")]
mod ffi {
    struct IniItemData {
        key: Vec<u8>,
        value: Vec<u8>,
    }

    struct IniSectionData {
        name: Vec<u8>,
        sorted_items: Vec<IniItemData>,
        ordered_items: Vec<IniItemData>,
    }

    struct IniSectionCheckData {
        name: String,
        crc: u32,
        reference: u32,
        length: u32,
    }

    struct XmlAttributeData {
        name: Vec<u8>,
        value: Vec<u8>,
    }

    struct XmlNodeData {
        name: Vec<u8>,
        text: Vec<u8>,
        has_text: bool,
        attributes: Vec<XmlAttributeData>,
        children: Vec<u32>,
    }

    struct VfsMeta {
        ok: bool,
        size: u32,
        crc: u32,
        mtime: u32,
    }

    struct LocatorEntryData {
        ok: bool,
        vfs: u32,
        crc: u32,
        ptr: u32,
        size_real: u32,
        size_compressed: u32,
        modif: u32,
        real_file_path: Vec<u8>,
    }

    struct LocatorItemData {
        name: Vec<u8>,
        size: u32,
        modif: u32,
        vfs: u32,
    }

    struct LocatorPathData {
        resolved: bool,
        ok: bool,
        path: Vec<u8>,
        vfs: u32,
        crc: u32,
        ptr: u32,
        size_real: u32,
        size_compressed: u32,
        modif: u32,
        real_file_path: Vec<u8>,
        from_archive: bool,
        source_path: Vec<u8>,
    }

    struct LocatorListData {
        resolved: bool,
        ok: bool,
        items: Vec<LocatorItemData>,
    }

    struct LocatorMountData {
        archives: u32,
        mounted: u32,
        registered: u32,
        zdb_dir: Vec<u8>,
    }

    struct LocatorCacheSync {
        copied: bool,
        existed: bool,
        previous_modif: u32,
    }

    struct LocatorCachedFile {
        ok: bool,
        existed: bool,
        previous_modif: u32,
        path: Vec<u8>,
    }

    struct LocatorBuildCopyData {
        ok: bool,
        copy_name: Vec<u8>,
        extra1: Vec<u8>,
        extra2: Vec<u8>,
    }

    struct FsLtxEntryData {
        id: Vec<u8>,
        root: Vec<u8>,
        add: Vec<u8>,
        def: Vec<u8>,
        capt: Vec<u8>,
        has_add: bool,
        has_def: bool,
        has_capt: bool,
        recurse: bool,
        notif: bool,
    }

    struct CpuIdInfo {
        features: u32,
        is_amd: bool,
        is_intel: bool,
        family: u8,
        model: u8,
        stepping: u8,
        vendor: Vec<u8>,
        model_name: Vec<u8>,
    }

    struct FileData {
        data: Vec<u8>,
    }

    struct NameData {
        name: Vec<u8>,
    }

    struct FileBatchData {
        ok: bool,
        items: Vec<FileData>,
    }

    struct ArchiveResultData {
        folder: Vec<u8>,
        archive: Vec<u8>,
        uncompressed: u64,
        compressed: u64,
    }

    struct ArchiveSmartData {
        ok: bool,
        results: Vec<ArchiveResultData>,
    }

    struct PvVector {
        x: f32,
        y: f32,
        z: f32,
    }

    struct SphereResult {
        x: f32,
        y: f32,
        z: f32,
        radius: f32,
    }

    unsafe extern "C++" {
        include!("xr_core_rust_cpp.h");

        type IniIncludeLoader;

        fn allowed(self: &IniIncludeLoader, path: &[u8]) -> bool;

        type LocatorInitHost;

        fn insert_path(self: &LocatorInitHost, alias: &[u8], state: usize, flags: u32) -> bool;
        fn set_ready(self: &LocatorInitHost);
        fn log(self: &LocatorInitHost, message: &[u8]);
        fn finish_logs(
            self: &LocatorInitHost,
            logs_dir: &[u8],
            latest: &[u8],
            debug: &[u8],
            no_log: bool,
        );
        fn set_path_root(self: &LocatorInitHost, alias: &[u8], root: &[u8]) -> bool;
        fn rescan_path(self: &LocatorInitHost, alias: &[u8]);

        type LocatorAuthHost;

        fn settings(self: &LocatorAuthHost) -> Vec<u8>;
        fn debug_save_settings(self: &LocatorAuthHost);
    }

    extern "Rust" {
        fn fs_exists(path: &[u8]) -> bool;
        fn fs_file_size(path: &[u8]) -> u64;
        fn fs_read_file(path: &[u8], ok: &mut bool) -> Vec<u8>;
        fn fs_write_file(path: &[u8], data: &[u8]) -> bool;
        fn fs_remove(path: &[u8]) -> bool;
        fn fs_create_directory(path: &[u8]) -> bool;
        fn fs_rename(from: &[u8], to: &[u8]) -> bool;
        fn fs_get_filename(path: &[u8]) -> Vec<u8>;
        fn fs_join_path(a: &[u8], b: &[u8]) -> Vec<u8>;
        fn fs_list_files(dir: &[u8], ext: &[u8]) -> Vec<NameData>;
        fn fs_read_files_many(paths: Vec<String>) -> FileBatchData;

        fn xml_parse(text: &[u8], ok: &mut bool, error: &mut Vec<u8>) -> Vec<XmlNodeData>;

        fn vfs_set_data_root(root: &[u8]);
        fn vfs_clear_data_root();
        fn vfs_mount(paths: Vec<String>, virtual_root: &[u8]) -> usize;
        fn vfs_unmount();
        fn vfs_is_mounted() -> bool;
        fn vfs_mounted_count() -> usize;
        fn vfs_exists(vpath: &[u8]) -> bool;
        fn vfs_file_size(vpath: &[u8]) -> u64;
        fn vfs_crc(vpath: &[u8]) -> u32;
        fn vfs_read(vpath: &[u8], ok: &mut bool) -> Vec<u8>;
        fn vfs_read_many(paths: Vec<String>) -> FileBatchData;
        fn vfs_prefetch(paths: Vec<String>);
        fn vfs_archive_meta(key: &[u8]) -> VfsMeta;
        fn vfs_list_archive_files() -> Vec<NameData>;
        fn vfs_list_last_archive_files() -> Vec<NameData>;
        fn vfs_list_disk_files() -> Vec<NameData>;
        fn vfs_list_virtual_files() -> Vec<NameData>;

        fn locator_reset();
        fn locator_count() -> usize;
        fn locator_contains(name: &[u8]) -> bool;
        fn locator_dev_flags(params: &[u8]) -> u32;
        fn locator_find(name: &[u8]) -> LocatorEntryData;
        fn locator_find_path(
            initial: &[u8],
            name: &[u8],
            ext: &[u8],
            dev_flags: u32,
        ) -> LocatorPathData;
        fn locator_register(
            name: &[u8],
            vfs: u32,
            crc: u32,
            ptr: u32,
            size_real: u32,
            size_compressed: u32,
            modif: u32,
            real_file_path: &[u8],
        );
        fn locator_list(path: &[u8], flags: u32, mask: &[u8]) -> Vec<LocatorItemData>;
        fn locator_list_path(
            initial: &[u8],
            path: &[u8],
            flags: u32,
            mask: &[u8],
            dev_flags: u32,
        ) -> LocatorListData;
        fn locator_scan(
            dir: &[u8],
            no_recurse: bool,
            need_exists_check: bool,
            addon_base: &[u8],
            addon_target: &[u8],
        ) -> bool;
        fn locator_rescan(dir: &[u8], recurse: bool, need_exists_check: bool) -> bool;
        fn locator_file_rename(src: &[u8], dest: &[u8], overwrite: bool) -> bool;
        fn locator_file_delete(name: &[u8]) -> bool;
        fn locator_copy_file(src: &[u8], dest: &[u8]) -> bool;
        fn locator_sync_cache(
            source: &[u8],
            cache: &[u8],
            size_real: u32,
            modif: u32,
        ) -> LocatorCacheSync;
        fn locator_check_cached_file(fname: &[u8], size_real: u32, modif: u32)
            -> LocatorCachedFile;
        fn locator_build_copy_plan(source_name: &[u8], extended: bool) -> LocatorBuildCopyData;
        fn locator_dir_delete(dir: &[u8], remove_files: bool) -> bool;
        fn locator_file_length(name: &[u8]) -> i32;
        fn locator_file_age(name: &[u8]) -> u32;
        fn locator_set_file_age(name: &[u8], age: u32) -> bool;
        fn locator_mount_zdb(
            zdb_dir: &[u8],
            game_data_root: &[u8],
            virtual_root: &[u8],
        ) -> LocatorMountData;
        fn locator_mount_zdb_roots(arch_root: &[u8], data_root: &[u8]) -> LocatorMountData;
        fn locator_mount_zdb_aliases(arch_alias: &[u8], data_alias: &[u8]) -> LocatorMountData;
        fn locator_parse_fs_ltx(
            text: &[u8],
            build_copy: bool,
            ok: &mut bool,
        ) -> Vec<FsLtxEntryData>;

        fn locator_initialize(
            host: &LocatorInitHost,
            flags: u32,
            target_folder: &[u8],
            fs_name: &[u8],
            default_fs_ltx: &[u8],
            app_path: &[u8],
            params: &[u8],
        ) -> u32;

        fn locator_auth_generate(
            host: &LocatorAuthHost,
            ignore: Vec<String>,
            important: Vec<String>,
            params: &[u8],
            debug_build: bool,
        ) -> u64;

        fn ini_parse(
            text: &[u8],
            dir: &[u8],
            loader: &IniIncludeLoader,
            ok: &mut bool,
        ) -> Vec<IniSectionData>;

        fn ini_load_store(
            text: &[u8],
            dir: &[u8],
            loader: &IniIncludeLoader,
            ok: &mut bool,
        ) -> usize;

        fn ini_store_document(store: usize, ordered: bool) -> Vec<u8>;
        fn ini_store_section_document(store: usize, section: &[u8]) -> Vec<u8>;
        fn ini_store_checked_document(store: usize, checks: Vec<IniSectionCheckData>) -> Vec<u8>;

        fn archive_crc32(data: &[u8]) -> u32;
        fn archive_crc32_continue(data: &[u8], starting_crc: u32) -> u32;
        fn archive_path_crc32(data: &[u8]) -> u32;

        fn clsid_to_text(id: u64, out: &mut [u8]);
        fn clsid_from_text(text: &[u8]) -> u64;

        fn cpuid_info() -> CpuIdInfo;

        fn pv_initialize_statics();
        fn pv_compress(x: f32, y: f32, z: f32) -> u16;
        fn pv_decompress(packed: u16) -> PvVector;

        fn fsphere_compute(vertices: &[f32]) -> SphereResult;
        fn net_decode_q16(value: u16, min: f32, max: f32) -> f32;
        fn net_decode_q8(value: u8, min: f32, max: f32) -> f32;
        fn net_read_q16(data: &[u8], pos: u32, min: f32, max: f32) -> f32;
        fn net_read_q8(data: &[u8], pos: u32, min: f32, max: f32) -> f32;
        fn net_read_dir(data: &[u8], pos: u32) -> PvVector;
        fn net_read_sdir(data: &[u8], pos: u32) -> PvVector;

        fn clipboard_copy(text: &[u8]);
        fn clipboard_paste(buffer: &mut [u8]);
        fn clipboard_update(text: &[u8]);

        fn timestamp() -> Vec<u8>;
        fn logs_set_paths(dir: &[u8], latest: &[u8], debug: &[u8]);
        fn logs_archive_current();

        fn strconcat6(
            dest: &mut [u8],
            s1: &[u8],
            s2: &[u8],
            s3: &[u8],
            s4: &[u8],
            s5: &[u8],
            s6: &[u8],
            count: u32,
        ) -> i32;

        fn trims_trim_left(buf: &mut [u8]) -> usize;
        fn trims_trim_right(buf: &mut [u8]) -> usize;
        fn trims_trim(buf: &mut [u8]) -> usize;
        fn trims_set_pos(src: &[u8], pos: u32, separator: u8) -> i32;
        fn trims_copy_val(src: &[u8], separator: u8) -> Vec<u8>;
        fn trims_get_item_count(src: &[u8], separator: u8) -> u32;
        fn trims_get_item(
            src: &[u8],
            index: i32,
            separator: u8,
            default: &[u8],
            do_trim: bool,
        ) -> Vec<u8>;
        fn trims_get_items(src: &[u8], start: i32, end: i32, separator: u8) -> Vec<u8>;
        fn trims_replace_item(src: &[u8], index: i32, new_item: &[u8], separator: u8) -> Vec<u8>;
        fn trims_replace_items(
            src: &[u8],
            start: i32,
            end: i32,
            new_items: &[u8],
            separator: u8,
        ) -> Vec<u8>;
        fn trims_change_symbol(src: &[u8], from: u8, to: u8) -> Vec<u8>;
        fn archive_compress_sequential(
            output_dir: &[u8],
            archive_name: &[u8],
            paths: &[u8],
            level: i32,
        ) -> bool;
        fn archive_pack_zdb(
            output_dir: &[u8],
            archive_name: &[u8],
            paths: &[u8],
            base_dir: &[u8],
            level: i32,
        ) -> bool;
        fn archive_pack_zdb_tree(
            output_dir: &[u8],
            archive_name: &[u8],
            base_dir: &[u8],
            level: i32,
        ) -> bool;
        fn archive_pack_zdb_smart(
            base_dir: &[u8],
            output_root: &[u8],
            resource_bins: u32,
            level: i32,
        ) -> ArchiveSmartData;
        fn archive_extract_entry(
            view: &[u8],
            local_offset: u32,
            comp_size: u32,
            uncomp_size: u32,
            method: u16,
            crc: u32,
            out: &mut [u8],
        ) -> bool;

    }
}

fn fs_exists(path: &[u8]) -> bool {
    xr_core::fs::exists(path)
}

fn fs_file_size(path: &[u8]) -> u64 {
    xr_core::fs::file_size(path)
}

fn fs_read_file(path: &[u8], ok: &mut bool) -> Vec<u8> {
    match xr_core::fs::read_file(path) {
        Some(data) => {
            *ok = true;
            data
        }
        None => {
            *ok = false;
            Vec::new()
        }
    }
}

fn fs_write_file(path: &[u8], data: &[u8]) -> bool {
    xr_core::fs::write_file(path, data)
}

fn fs_remove(path: &[u8]) -> bool {
    xr_core::fs::remove(path)
}

fn fs_create_directory(path: &[u8]) -> bool {
    xr_core::fs::create_directory(path)
}

fn fs_rename(from: &[u8], to: &[u8]) -> bool {
    xr_core::fs::rename(from, to)
}

fn fs_get_filename(path: &[u8]) -> Vec<u8> {
    xr_core::fs::get_filename(path)
}

fn fs_join_path(a: &[u8], b: &[u8]) -> Vec<u8> {
    xr_core::fs::join_path(a, b)
}

fn names_to_cxx(names: Vec<Vec<u8>>) -> Vec<ffi::NameData> {
    names
        .into_iter()
        .map(|name| ffi::NameData { name })
        .collect()
}

fn fs_list_files(dir: &[u8], ext: &[u8]) -> Vec<ffi::NameData> {
    names_to_cxx(xr_core::fs::list_files(dir, ext))
}

fn fs_read_files_many(paths: Vec<String>) -> ffi::FileBatchData {
    let paths = paths_from_strings(paths);
    if paths.is_empty() {
        return ffi::FileBatchData {
            ok: true,
            items: Vec::new(),
        };
    }

    let mut items: Vec<Option<Vec<u8>>> = vec![None; paths.len()];
    let parallel =
        paths.len() > 1 && xr_core::threads::is_running() && !xr_core::threads::is_inside();
    let ok = AtomicBool::new(true);
    if parallel {
        let workers = xr_core::threads::num_threads().max(1) as usize;
        let chunk_size = paths.len().div_ceil(workers);
        std::thread::scope(|scope| {
            for (path_chunk, item_chunk) in
                paths.chunks(chunk_size).zip(items.chunks_mut(chunk_size))
            {
                let ok = &ok;
                scope.spawn(move || {
                    for (path, item) in path_chunk.iter().zip(item_chunk.iter_mut()) {
                        match xr_core::fs::read_file(path) {
                            Some(data) => *item = Some(data),
                            None => ok.store(false, Ordering::Relaxed),
                        }
                    }
                });
            }
        });
    } else {
        for (path, item) in paths.iter().zip(items.iter_mut()) {
            match xr_core::fs::read_file(path) {
                Some(data) => *item = Some(data),
                None => ok.store(false, Ordering::Relaxed),
            }
        }
    }

    ffi::FileBatchData {
        ok: ok.load(Ordering::Relaxed),
        items: items
            .into_iter()
            .map(|data| ffi::FileData {
                data: data.unwrap_or_default(),
            })
            .collect(),
    }
}

fn vfs_set_data_root(root: &[u8]) {
    xr_core::vfs::set_data_root(root);
}

fn vfs_clear_data_root() {
    xr_core::vfs::clear_data_root();
}

fn vfs_mount(paths: Vec<String>, virtual_root: &[u8]) -> usize {
    xr_core::vfs::mount(&paths_from_strings(paths), virtual_root)
}

fn vfs_unmount() {
    xr_core::vfs::unmount();
}

fn vfs_is_mounted() -> bool {
    xr_core::vfs::is_mounted()
}

fn vfs_mounted_count() -> usize {
    xr_core::vfs::mounted_count()
}

fn vfs_exists(vpath: &[u8]) -> bool {
    xr_core::vfs::virtual_exists(vpath)
}

fn vfs_file_size(vpath: &[u8]) -> u64 {
    xr_core::vfs::virtual_file_size(vpath)
}

fn vfs_crc(vpath: &[u8]) -> u32 {
    xr_core::vfs::virtual_crc(vpath)
}

fn vfs_read(vpath: &[u8], ok: &mut bool) -> Vec<u8> {
    match xr_core::vfs::read_virtual(vpath) {
        Some(data) => {
            *ok = true;
            data
        }
        None => {
            *ok = false;
            Vec::new()
        }
    }
}

fn vfs_read_many(paths: Vec<String>) -> ffi::FileBatchData {
    let (ok, results) = xr_core::vfs::read_many(&paths_from_strings(paths));
    ffi::FileBatchData {
        ok,
        items: results
            .into_iter()
            .map(|data| ffi::FileData { data })
            .collect(),
    }
}

fn vfs_prefetch(paths: Vec<String>) {
    xr_core::vfs::prefetch(&paths_from_strings(paths));
}

fn vfs_archive_meta(key: &[u8]) -> ffi::VfsMeta {
    match xr_core::vfs::archive_meta(key) {
        Some((size, crc, mtime)) => ffi::VfsMeta {
            ok: true,
            size,
            crc,
            mtime,
        },
        None => ffi::VfsMeta {
            ok: false,
            size: 0,
            crc: 0,
            mtime: 0,
        },
    }
}

fn vfs_list_archive_files() -> Vec<ffi::NameData> {
    names_to_cxx(xr_core::vfs::list_archive_files())
}

fn vfs_list_last_archive_files() -> Vec<ffi::NameData> {
    names_to_cxx(xr_core::vfs::list_last_archive_files())
}

fn vfs_list_disk_files() -> Vec<ffi::NameData> {
    names_to_cxx(xr_core::vfs::list_disk_files())
}

fn vfs_list_virtual_files() -> Vec<ffi::NameData> {
    names_to_cxx(xr_core::vfs::list_virtual_files())
}

fn ini_item_to_cxx(item: &xr_core::ini::Item) -> ffi::IniItemData {
    ffi::IniItemData {
        key: item.key.clone(),
        value: item.value.clone(),
    }
}

fn parse_ini(
    text: &[u8],
    dir: &[u8],
    loader: &ffi::IniIncludeLoader,
) -> Option<xr_core::ini::IniFile> {
    let mut load = |path: &[u8]| -> Option<Vec<u8>> {
        if !loader.allowed(path) {
            return Some(Vec::new());
        }
        xr_core::locator::read_file(path)
    };

    xr_core::ini::parse_with_loader(text, dir, &mut load).ok()
}

fn ini_parse(
    text: &[u8],
    dir: &[u8],
    loader: &ffi::IniIncludeLoader,
    ok: &mut bool,
) -> Vec<ffi::IniSectionData> {
    *ok = false;
    let Some(ini) = parse_ini(text, dir, loader) else {
        return Vec::new();
    };
    *ok = true;
    ini.sections()
        .iter()
        .map(|section| ffi::IniSectionData {
            name: section.name.clone(),
            sorted_items: section.data().iter().map(ini_item_to_cxx).collect(),
            ordered_items: section.ordered().iter().map(ini_item_to_cxx).collect(),
        })
        .collect()
}

fn ini_load_store(text: &[u8], dir: &[u8], loader: &ffi::IniIncludeLoader, ok: &mut bool) -> usize {
    *ok = false;
    let Some(ini) = parse_ini(text, dir, loader) else {
        return 0;
    };
    *ok = true;
    Box::into_raw(Box::new(xr_core::ini_store::from_ini(ini))) as usize
}

fn ini_store_document(store: usize, ordered: bool) -> Vec<u8> {
    let Some(store) = (unsafe { (store as *const xr_core::ini_store::IniStore).as_ref() }) else {
        return Vec::new();
    };
    store.format_document(ordered)
}

fn ini_store_section_document(store: usize, section: &[u8]) -> Vec<u8> {
    let Some(store) = (unsafe { (store as *const xr_core::ini_store::IniStore).as_ref() }) else {
        return Vec::new();
    };
    store.format_section(section)
}

fn ini_store_checked_document(store: usize, checks: Vec<ffi::IniSectionCheckData>) -> Vec<u8> {
    let Some(store) = (unsafe { (store as *const xr_core::ini_store::IniStore).as_ref() }) else {
        return Vec::new();
    };
    let checks: Vec<_> = checks
        .into_iter()
        .map(|check| (check.name, check.crc, check.reference, check.length))
        .collect();
    store.format_checked(&checks)
}

fn xml_bytes(value: String, windows_1251: bool) -> Vec<u8> {
    if windows_1251 {
        encoding_rs::WINDOWS_1251.encode(&value).0.into_owned()
    } else {
        value.into_bytes()
    }
}

fn xml_parse(text: &[u8], ok: &mut bool, error: &mut Vec<u8>) -> Vec<ffi::XmlNodeData> {
    match xr_core::xml::parse_with_encoding(text) {
        Ok((nodes, windows_1251)) => {
            *ok = true;
            error.clear();
            nodes
                .into_iter()
                .map(|node| ffi::XmlNodeData {
                    name: xml_bytes(node.name, windows_1251),
                    text: xml_bytes(node.text, windows_1251),
                    has_text: node.has_text,
                    attributes: node
                        .attributes
                        .into_iter()
                        .map(|attribute| ffi::XmlAttributeData {
                            name: xml_bytes(attribute.name, windows_1251),
                            value: xml_bytes(attribute.value, windows_1251),
                        })
                        .collect(),
                    children: node.children,
                })
                .collect()
        }
        Err(err) => {
            *ok = false;
            *error = err.to_string().into_bytes();
            Vec::new()
        }
    }
}

fn paths_from_strings(paths: Vec<String>) -> Vec<Vec<u8>> {
    paths.into_iter().map(String::into_bytes).collect()
}

fn split_paths(blob: &[u8]) -> Vec<Vec<u8>> {
    if blob.is_empty() {
        return Vec::new();
    }
    blob.split(|&byte| byte == 0)
        .map(|path| path.to_vec())
        .collect()
}

fn archive_crc32(data: &[u8]) -> u32 {
    xr_core::archive::crc32(data)
}

fn archive_crc32_continue(data: &[u8], starting_crc: u32) -> u32 {
    xr_core::archive::crc32_continue(data, starting_crc)
}

fn archive_path_crc32(data: &[u8]) -> u32 {
    xr_core::archive::path_crc32(data)
}

fn clsid_to_text(id: u64, out: &mut [u8]) {
    xr_core::clsid::to_text(id, out);
}

fn clsid_from_text(text: &[u8]) -> u64 {
    xr_core::clsid::from_text(text)
}

fn cpuid_info() -> ffi::CpuIdInfo {
    let info = xr_core::cpu::query();
    ffi::CpuIdInfo {
        features: info.features,
        is_amd: info.is_amd,
        is_intel: info.is_intel,
        family: info.family,
        model: info.model,
        stepping: info.stepping,
        vendor: info.vendor,
        model_name: info.model_name,
    }
}

fn pv_initialize_statics() {
    xr_core::compressed_normal::initialize();
}

fn pv_compress(x: f32, y: f32, z: f32) -> u16 {
    xr_core::compressed_normal::compress(x, y, z)
}

fn pv_decompress(packed: u16) -> ffi::PvVector {
    let (x, y, z) = xr_core::compressed_normal::decompress(packed);
    ffi::PvVector { x, y, z }
}

fn fsphere_compute(vertices: &[f32]) -> ffi::SphereResult {
    let sphere = xr_core::sphere::compute(vertices);
    ffi::SphereResult {
        x: sphere.center.x,
        y: sphere.center.y,
        z: sphere.center.z,
        radius: sphere.radius,
    }
}

fn net_decode_q16(value: u16, min: f32, max: f32) -> f32 {
    xr_core::net::decode_q16(value, min, max)
}

fn net_decode_q8(value: u8, min: f32, max: f32) -> f32 {
    xr_core::net::decode_q8(value, min, max)
}

fn net_read_q16(data: &[u8], pos: u32, min: f32, max: f32) -> f32 {
    xr_core::net::read_q16(data, pos, min, max)
}

fn net_read_q8(data: &[u8], pos: u32, min: f32, max: f32) -> f32 {
    xr_core::net::read_q8(data, pos, min, max)
}

fn net_read_dir(data: &[u8], pos: u32) -> ffi::PvVector {
    let vector = xr_core::net::read_dir(data, pos);
    ffi::PvVector {
        x: vector.x,
        y: vector.y,
        z: vector.z,
    }
}

fn net_read_sdir(data: &[u8], pos: u32) -> ffi::PvVector {
    let vector = xr_core::net::read_sdir(data, pos);
    ffi::PvVector {
        x: vector.x,
        y: vector.y,
        z: vector.z,
    }
}

fn clipboard_copy(text: &[u8]) {
    xr_core::clipboard::copy(text);
}

fn clipboard_paste(buffer: &mut [u8]) {
    xr_core::clipboard::paste(buffer);
}

fn clipboard_update(text: &[u8]) {
    xr_core::clipboard::update(text);
}

fn timestamp() -> Vec<u8> {
    xr_core::timestamp()
}

#[derive(Clone)]
struct LogPaths {
    dir: Vec<u8>,
    latest: Vec<u8>,
    debug: Vec<u8>,
}

static LOG_PATHS: std::sync::Mutex<Option<LogPaths>> = std::sync::Mutex::new(None);

fn logs_set_paths(dir: &[u8], latest: &[u8], debug: &[u8]) {
    let mut paths = LOG_PATHS.lock().unwrap();
    *paths = Some(LogPaths {
        dir: dir.to_vec(),
        latest: latest.to_vec(),
        debug: debug.to_vec(),
    });
}

fn logs_archive_current() {
    let Some(paths) = LOG_PATHS.lock().unwrap().as_ref().cloned() else {
        return;
    };
    if paths.dir.is_empty() {
        return;
    }

    let mut archive_dir = paths.dir;
    archive_dir.extend_from_slice(b"archives\\");
    xr_core::fs::create_directory(&archive_dir);

    let mut archive_name = b"log_".to_vec();
    archive_name.extend_from_slice(&xr_core::timestamp());
    archive_name.extend_from_slice(b".zst");

    let files = [paths.latest, paths.debug];
    xr_core::archive::compress_files_sequential(&archive_dir, &archive_name, &files, 3);
}

fn strconcat6(
    dest: &mut [u8],
    s1: &[u8],
    s2: &[u8],
    s3: &[u8],
    s4: &[u8],
    s5: &[u8],
    s6: &[u8],
    count: u32,
) -> i32 {
    let parts = [s1, s2, s3, s4, s5, s6];
    let count = (count as usize).min(parts.len());
    xr_core::concat::concat(dest, &parts[..count])
}

fn trims_trim_left(buf: &mut [u8]) -> usize {
    xr_core::trims::trim_left(buf)
}

fn trims_trim_right(buf: &mut [u8]) -> usize {
    xr_core::trims::trim_right(buf)
}

fn trims_trim(buf: &mut [u8]) -> usize {
    xr_core::trims::trim(buf)
}

fn trims_set_pos(src: &[u8], pos: u32, separator: u8) -> i32 {
    xr_core::trims::set_pos(src, pos, separator)
}

fn trims_copy_val(src: &[u8], separator: u8) -> Vec<u8> {
    xr_core::trims::copy_val(src, separator)
}

fn trims_get_item_count(src: &[u8], separator: u8) -> u32 {
    xr_core::trims::get_item_count(src, separator)
}

fn trims_get_item(src: &[u8], index: i32, separator: u8, default: &[u8], do_trim: bool) -> Vec<u8> {
    xr_core::trims::get_item(src, index, separator, default, do_trim)
}

fn trims_get_items(src: &[u8], start: i32, end: i32, separator: u8) -> Vec<u8> {
    xr_core::trims::get_items(src, start, end, separator)
}

fn trims_replace_item(src: &[u8], index: i32, new_item: &[u8], separator: u8) -> Vec<u8> {
    xr_core::trims::replace_item(src, index, new_item, separator)
}

fn trims_replace_items(
    src: &[u8],
    start: i32,
    end: i32,
    new_items: &[u8],
    separator: u8,
) -> Vec<u8> {
    xr_core::trims::replace_items(src, start, end, new_items, separator)
}

fn trims_change_symbol(src: &[u8], from: u8, to: u8) -> Vec<u8> {
    xr_core::trims::change_symbol(src, from, to)
}

fn archive_compress_sequential(
    output_dir: &[u8],
    archive_name: &[u8],
    paths: &[u8],
    level: i32,
) -> bool {
    xr_core::archive::compress_files_sequential(
        output_dir,
        archive_name,
        &split_paths(paths),
        level,
    )
}

fn archive_pack_zdb(
    output_dir: &[u8],
    archive_name: &[u8],
    paths: &[u8],
    base_dir: &[u8],
    level: i32,
) -> bool {
    xr_core::archive::pack_zdb(
        output_dir,
        archive_name,
        &split_paths(paths),
        base_dir,
        level,
    )
}

fn archive_pack_zdb_tree(
    output_dir: &[u8],
    archive_name: &[u8],
    base_dir: &[u8],
    level: i32,
) -> bool {
    xr_core::archive::pack_zdb_tree(output_dir, archive_name, base_dir, level)
}

fn archive_pack_zdb_smart(
    base_dir: &[u8],
    output_root: &[u8],
    resource_bins: u32,
    level: i32,
) -> ffi::ArchiveSmartData {
    let (ok, results) =
        xr_core::archive::pack_zdb_smart(base_dir, output_root, resource_bins, level);
    ffi::ArchiveSmartData {
        ok,
        results: results
            .into_iter()
            .map(|result| ffi::ArchiveResultData {
                folder: result.folder,
                archive: result.archive,
                uncompressed: result.uncompressed,
                compressed: result.compressed,
            })
            .collect(),
    }
}

fn archive_extract_entry(
    view: &[u8],
    local_offset: u32,
    comp_size: u32,
    uncomp_size: u32,
    method: u16,
    crc: u32,
    out: &mut [u8],
) -> bool {
    xr_core::archive::extract_entry(view, local_offset, comp_size, uncomp_size, method, crc, out)
}

fn locator_reset() {
    xr_core::locator::reset();
}

fn locator_count() -> usize {
    xr_core::locator::count()
}

fn locator_contains(name: &[u8]) -> bool {
    xr_core::locator::contains(name)
}

fn locator_dev_flags(params: &[u8]) -> u32 {
    xr_core::locator::dev_flags(params)
}

fn locator_find(name: &[u8]) -> ffi::LocatorEntryData {
    match xr_core::locator::find(name) {
        Some(rec) => ffi::LocatorEntryData {
            ok: true,
            vfs: rec.vfs,
            crc: rec.crc,
            ptr: rec.ptr,
            size_real: rec.size_real,
            size_compressed: rec.size_compressed,
            modif: rec.modif,
            real_file_path: rec.real_file_path,
        },
        None => ffi::LocatorEntryData {
            ok: false,
            vfs: 0,
            crc: 0,
            ptr: 0,
            size_real: 0,
            size_compressed: 0,
            modif: 0,
            real_file_path: Vec::new(),
        },
    }
}

fn locator_find_path(
    initial: &[u8],
    name: &[u8],
    ext: &[u8],
    dev_flags: u32,
) -> ffi::LocatorPathData {
    let mut composed = name.to_vec();
    if !ext.is_empty() {
        composed.extend_from_slice(ext);
    }
    let path = if initial.is_empty() {
        composed.to_ascii_lowercase()
    } else {
        match xr_core::locator::resolve_read_path(initial, &composed, dev_flags) {
            Some((resolved, _)) => resolved,
            None => {
                return ffi::LocatorPathData {
                    resolved: false,
                    ok: false,
                    path: Vec::new(),
                    vfs: 0,
                    crc: 0,
                    ptr: 0,
                    size_real: 0,
                    size_compressed: 0,
                    modif: 0,
                    real_file_path: Vec::new(),
                    from_archive: false,
                    source_path: Vec::new(),
                };
            }
        }
    };
    match xr_core::locator::find(&path) {
        Some(rec) => {
            let from_archive = rec.vfs != xr_core::locator::VFS_DISK;
            let source_path = if from_archive || rec.real_file_path.is_empty() {
                path.clone()
            } else {
                rec.real_file_path.clone()
            };
            ffi::LocatorPathData {
                resolved: true,
                ok: true,
                path,
                vfs: rec.vfs,
                crc: rec.crc,
                ptr: rec.ptr,
                size_real: rec.size_real,
                size_compressed: rec.size_compressed,
                modif: rec.modif,
                real_file_path: rec.real_file_path,
                from_archive,
                source_path,
            }
        }
        None => ffi::LocatorPathData {
            resolved: true,
            ok: false,
            path,
            vfs: 0,
            crc: 0,
            ptr: 0,
            size_real: 0,
            size_compressed: 0,
            modif: 0,
            real_file_path: Vec::new(),
            from_archive: false,
            source_path: Vec::new(),
        },
    }
}

fn locator_register(
    name: &[u8],
    vfs: u32,
    crc: u32,
    ptr: u32,
    size_real: u32,
    size_compressed: u32,
    modif: u32,
    real_file_path: &[u8],
) {
    xr_core::locator::register(
        name,
        vfs,
        crc,
        ptr,
        size_real,
        size_compressed,
        modif,
        real_file_path,
    );
}

fn locator_list(path: &[u8], flags: u32, mask: &[u8]) -> Vec<ffi::LocatorItemData> {
    xr_core::locator::list(path, flags, mask)
        .into_iter()
        .map(|item| ffi::LocatorItemData {
            name: item.name,
            size: item.size,
            modif: item.modif,
            vfs: item.vfs,
        })
        .collect()
}

fn locator_list_path(
    initial: &[u8],
    path: &[u8],
    flags: u32,
    mask: &[u8],
    dev_flags: u32,
) -> ffi::LocatorListData {
    let resolved = if initial.is_empty() {
        path.to_vec()
    } else {
        match xr_core::locator::resolve_read_path(initial, path, dev_flags) {
            Some((resolved, _)) => resolved,
            None => {
                return ffi::LocatorListData {
                    resolved: false,
                    ok: false,
                    items: Vec::new(),
                };
            }
        }
    };
    let base = xr_core::locator::list_base(&resolved, dev_flags);
    if !xr_core::locator::contains(&base) {
        return ffi::LocatorListData {
            resolved: true,
            ok: false,
            items: Vec::new(),
        };
    }
    let items = xr_core::locator::list(&base, flags, mask)
        .into_iter()
        .map(|item| ffi::LocatorItemData {
            name: item.name,
            size: item.size,
            modif: item.modif,
            vfs: item.vfs,
        })
        .collect();
    ffi::LocatorListData {
        resolved: true,
        ok: true,
        items,
    }
}

fn locator_scan(
    dir: &[u8],
    no_recurse: bool,
    need_exists_check: bool,
    addon_base: &[u8],
    addon_target: &[u8],
) -> bool {
    xr_core::locator::scan(dir, no_recurse, need_exists_check, addon_base, addon_target)
}

fn locator_rescan(dir: &[u8], recurse: bool, need_exists_check: bool) -> bool {
    xr_core::locator::rescan(dir, recurse, need_exists_check)
}

fn locator_file_rename(src: &[u8], dest: &[u8], overwrite: bool) -> bool {
    xr_core::locator::file_rename(src, dest, overwrite)
}

fn locator_file_delete(name: &[u8]) -> bool {
    xr_core::locator::file_delete(name)
}

fn locator_copy_file(src: &[u8], dest: &[u8]) -> bool {
    xr_core::locator::copy_file(src, dest)
}

fn locator_sync_cache(
    source: &[u8],
    cache: &[u8],
    size_real: u32,
    modif: u32,
) -> ffi::LocatorCacheSync {
    let result = xr_core::locator::sync_cache_file(source, cache, size_real, modif);
    ffi::LocatorCacheSync {
        copied: result.copied,
        existed: result.existed,
        previous_modif: result.previous_modif,
    }
}

fn locator_check_cached_file(fname: &[u8], size_real: u32, modif: u32) -> ffi::LocatorCachedFile {
    match xr_core::locator::check_cached_file(fname, size_real, modif) {
        Some(result) => ffi::LocatorCachedFile {
            ok: true,
            existed: result.existed,
            previous_modif: result.previous_modif,
            path: result.path,
        },
        None => ffi::LocatorCachedFile {
            ok: false,
            existed: false,
            previous_modif: 0,
            path: Vec::new(),
        },
    }
}

fn locator_build_copy_plan(source_name: &[u8], extended: bool) -> ffi::LocatorBuildCopyData {
    match xr_core::locator::build_copy_plan(source_name, extended) {
        Some(plan) => ffi::LocatorBuildCopyData {
            ok: true,
            copy_name: plan.copy_name,
            extra1: plan.extra1,
            extra2: plan.extra2,
        },
        None => ffi::LocatorBuildCopyData {
            ok: false,
            copy_name: Vec::new(),
            extra1: Vec::new(),
            extra2: Vec::new(),
        },
    }
}

fn locator_dir_delete(dir: &[u8], remove_files: bool) -> bool {
    xr_core::locator::dir_delete(dir, remove_files)
}

fn locator_file_length(name: &[u8]) -> i32 {
    xr_core::locator::file_length(name)
}

fn locator_file_age(name: &[u8]) -> u32 {
    xr_core::locator::file_age(name)
}

fn locator_set_file_age(name: &[u8], age: u32) -> bool {
    xr_core::locator::set_file_age(name, age)
}

fn locator_mount_zdb(
    zdb_dir: &[u8],
    game_data_root: &[u8],
    virtual_root: &[u8],
) -> ffi::LocatorMountData {
    let result = xr_core::locator::mount_zdb(zdb_dir, game_data_root, virtual_root);
    ffi::LocatorMountData {
        archives: result.archives,
        mounted: result.mounted,
        registered: result.registered,
        zdb_dir: zdb_dir.to_vec(),
    }
}

fn locator_mount_zdb_roots(arch_root: &[u8], data_root: &[u8]) -> ffi::LocatorMountData {
    let (zdb_dir, result) = xr_core::locator::mount_zdb_roots(arch_root, data_root);
    ffi::LocatorMountData {
        archives: result.archives,
        mounted: result.mounted,
        registered: result.registered,
        zdb_dir,
    }
}

fn locator_mount_zdb_aliases(arch_alias: &[u8], data_alias: &[u8]) -> ffi::LocatorMountData {
    match xr_core::locator::mount_zdb_aliases(arch_alias, data_alias) {
        Some((zdb_dir, result)) => ffi::LocatorMountData {
            archives: result.archives,
            mounted: result.mounted,
            registered: result.registered,
            zdb_dir,
        },
        None => ffi::LocatorMountData {
            archives: 0,
            mounted: 0,
            registered: 0,
            zdb_dir: Vec::new(),
        },
    }
}

fn locator_parse_fs_ltx(text: &[u8], build_copy: bool, ok: &mut bool) -> Vec<ffi::FsLtxEntryData> {
    let (entries, parsed) = xr_core::locator::parse_fs_ltx(text, build_copy);
    *ok = parsed;
    entries
        .into_iter()
        .map(|entry| ffi::FsLtxEntryData {
            id: entry.id,
            root: entry.root,
            add: entry.add,
            def: entry.def,
            capt: entry.capt,
            has_add: entry.has_add,
            has_def: entry.has_def,
            has_capt: entry.has_capt,
            recurse: entry.recurse,
            notif: entry.notif,
        })
        .collect()
}

struct LocatorInitHostRef<'a>(&'a ffi::LocatorInitHost);

impl xr_core::locator_init::Host for LocatorInitHostRef<'_> {
    fn insert_path(&self, alias: &[u8], state: usize, flags: u32) -> bool {
        self.0.insert_path(alias, state, flags)
    }

    fn set_ready(&self) {
        self.0.set_ready();
    }

    fn log(&self, message: &[u8]) {
        self.0.log(message);
    }

    fn finish_logs(&self, logs_dir: &[u8], latest: &[u8], debug: &[u8], no_log: bool) {
        self.0.finish_logs(logs_dir, latest, debug, no_log);
    }

    fn set_path_root(&self, alias: &[u8], root: &[u8]) -> bool {
        self.0.set_path_root(alias, root)
    }

    fn rescan_path(&self, alias: &[u8]) {
        self.0.rescan_path(alias);
    }
}

fn locator_initialize(
    host: &ffi::LocatorInitHost,
    flags: u32,
    target_folder: &[u8],
    fs_name: &[u8],
    default_fs_ltx: &[u8],
    app_path: &[u8],
    params: &[u8],
) -> u32 {
    xr_core::locator_init::initialize(
        &LocatorInitHostRef(host),
        flags,
        target_folder,
        fs_name,
        default_fs_ltx,
        app_path,
        params,
    )
}

fn find_bytes(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    haystack
        .windows(needle.len())
        .position(|window| window == needle)
}

fn locator_auth_generate(
    host: &ffi::LocatorAuthHost,
    ignore: Vec<String>,
    important: Vec<String>,
    params: &[u8],
    debug_build: bool,
) -> u64 {
    let debug = find_bytes(params, b"auth_debug").is_some();
    if debug_build && debug {
        host.debug_save_settings();
    }
    if debug_build {
        if let Some(pos) = find_bytes(params, b"asdf ") {
            let code = params[pos + 5..]
                .split(|byte| byte.is_ascii_whitespace())
                .find(|token| !token.is_empty())
                .and_then(|token| std::str::from_utf8(token).ok())
                .and_then(|token| token.parse::<i64>().ok())
                .unwrap_or(0);
            return code as u64;
        }
    }

    let settings = host.settings();
    let ignore: Vec<Vec<u8>> = ignore.iter().map(|item| item.as_bytes().to_vec()).collect();
    let important: Vec<Vec<u8>> = important
        .iter()
        .map(|item| item.as_bytes().to_vec())
        .collect();
    let code = xr_core::locator::auth_runtime(&settings, &ignore, &important, |name| {
        let crc = xr_core::locator::auth_file_crc(name);
        if debug_build && debug {
            if let Some(value) = crc {
                xr_core::locator::log_auth_file(name, value);
            }
        }
        crc
    });
    if debug {
        xr_core::locator::log_auth_code(code);
    }
    code
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_init(state: *mut TimerState) {
    if let Some(state) = state.as_mut() {
        state.init();
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_base_start(state: *mut TimerState, now: u64) {
    if let Some(state) = state.as_mut() {
        state.base_start(now);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_base_elapsed_ticks(state: *const TimerState, now: u64) -> u64 {
    state
        .as_ref()
        .map(|state| state.base_elapsed_ticks(now))
        .unwrap_or(0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_base_elapsed_ms(
    state: *const TimerState,
    now: u64,
    frequency: u64,
) -> u32 {
    state
        .as_ref()
        .map(|state| xr_core::timer::elapsed_ms(state.base_elapsed_ticks(now), frequency))
        .unwrap_or(0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_base_elapsed_sec(
    state: *const TimerState,
    now: u64,
    frequency: u64,
) -> f32 {
    state
        .as_ref()
        .map(|state| xr_core::timer::elapsed_sec(state.base_elapsed_ticks(now), frequency))
        .unwrap_or(0.0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_start(state: *mut TimerState, now: u64) {
    if let Some(state) = state.as_mut() {
        state.start(now);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_elapsed_ticks(state: *const TimerState, now: u64) -> u64 {
    state
        .as_ref()
        .map(|state| state.elapsed_ticks(now))
        .unwrap_or(0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_elapsed_ms(
    state: *const TimerState,
    now: u64,
    frequency: u64,
) -> u32 {
    state
        .as_ref()
        .map(|state| xr_core::timer::elapsed_ms(state.elapsed_ticks(now), frequency))
        .unwrap_or(0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_elapsed_sec(
    state: *const TimerState,
    now: u64,
    frequency: u64,
) -> f32 {
    state
        .as_ref()
        .map(|state| xr_core::timer::elapsed_sec(state.elapsed_ticks(now), frequency))
        .unwrap_or(0.0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_set_time_factor(state: *mut TimerState, factor: f32, now: u64) {
    if let Some(state) = state.as_mut() {
        state.set_time_factor(factor, now);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_time_factor(state: *const TimerState) -> f32 {
    state.as_ref().map(|state| state.time_factor).unwrap_or(1.0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_pause(state: *mut TimerState, pause: i32, now: u64) {
    if let Some(state) = state.as_mut() {
        state.pause(pause != 0, now);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_paused(state: *const TimerState) -> i32 {
    state
        .as_ref()
        .map(|state| i32::from(state.paused != 0))
        .unwrap_or(0)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_stat_begin(
    state: *mut TimerState,
    accum: *mut u64,
    count: *mut u32,
    enabled: i32,
    now: u64,
) {
    if enabled == 0 {
        return;
    }
    if let (Some(state), Some(accum), Some(count)) =
        (state.as_mut(), accum.as_mut(), count.as_mut())
    {
        *count = count.wrapping_add(1);
        state.start(now);
        let _ = accum;
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_stat_end(
    state: *const TimerState,
    accum: *mut u64,
    enabled: i32,
    now: u64,
) {
    if enabled == 0 {
        return;
    }
    if let (Some(state), Some(accum)) = (state.as_ref(), accum.as_mut()) {
        *accum = accum.wrapping_add(state.elapsed_ticks(now));
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_stat_frame_start(accum: *mut u64, count: *mut u32) {
    if let Some(accum) = accum.as_mut() {
        *accum = 0;
    }
    if let Some(count) = count.as_mut() {
        *count = 0;
    }
}

#[no_mangle]
pub extern "C" fn xr_timer_stat_frame_end(accum: u64, result: f32, frequency: u64) -> f32 {
    xr_core::timer::stat_frame_end(accum, result, frequency)
}

#[no_mangle]
pub extern "C" fn xr_timer_stat_elapsed_ms(accum: u64, frequency: u64) -> u32 {
    xr_core::timer::elapsed_ms(accum, frequency)
}

#[no_mangle]
pub extern "C" fn xr_timer_stat_elapsed_sec(accum: u64, frequency: u64) -> f32 {
    xr_core::timer::elapsed_sec(accum, frequency)
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_pause_register(timer: *mut c_void) {
    xr_core::timer::pause_register(timer);
}

#[no_mangle]
pub unsafe extern "C" fn xr_timer_pause_unregister(timer: *mut c_void) {
    xr_core::timer::pause_unregister(timer);
}

#[no_mangle]
pub extern "C" fn xr_timer_pause_set(paused: i32) {
    xr_core::timer::pause_set(paused != 0);
}

#[no_mangle]
pub extern "C" fn xr_timer_pause_paused() -> i32 {
    i32::from(xr_core::timer::pause_paused())
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_init(packet: *mut XrNetPacket) {
    xr_core::net_packet::init(packet);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_construct(packet: *mut XrNetPacket, source: *const u8, size: u32) {
    xr_core::net_packet::construct(packet, source, size);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_write_start(packet: *mut XrNetPacket) {
    xr_core::net_packet::write_start(packet);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_begin(packet: *mut XrNetPacket, packet_type: u16) {
    xr_core::net_packet::w_begin(packet, packet_type);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_write(packet: *mut XrNetPacket, source: *const u8, len: u32) {
    xr_core::net_packet::write(packet, source, len);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_seek(
    packet: *mut XrNetPacket,
    pos: u32,
    source: *const u8,
    len: u32,
) {
    xr_core::net_packet::w_seek(packet, pos, source, len);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_tell(packet: *mut XrNetPacket) -> u32 {
    xr_core::net_packet::w_tell(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_float(packet: *mut XrNetPacket, value: f32) {
    xr_core::net_packet::w_float(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_vec3_raw(packet: *mut XrNetPacket, value: *const f32) {
    xr_core::net_packet::w_vec3(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_vec4_raw(packet: *mut XrNetPacket, value: *const f32) {
    xr_core::net_packet::w_vec4(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_u64(packet: *mut XrNetPacket, value: u64) {
    xr_core::net_packet::w_u64(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_s64(packet: *mut XrNetPacket, value: i64) {
    xr_core::net_packet::w_s64(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_u32(packet: *mut XrNetPacket, value: u32) {
    xr_core::net_packet::w_u32(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_s32(packet: *mut XrNetPacket, value: i32) {
    xr_core::net_packet::w_s32(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_u16(packet: *mut XrNetPacket, value: u16) {
    xr_core::net_packet::w_u16(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_s16(packet: *mut XrNetPacket, value: i16) {
    xr_core::net_packet::w_s16(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_u8(packet: *mut XrNetPacket, value: u8) {
    xr_core::net_packet::w_u8(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_s8(packet: *mut XrNetPacket, value: i8) {
    xr_core::net_packet::w_s8(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_float_q16(
    packet: *mut XrNetPacket,
    value: f32,
    min: f32,
    max: f32,
) {
    xr_core::net_packet::w_float_q16(packet, value, min, max);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_float_q8(
    packet: *mut XrNetPacket,
    value: f32,
    min: f32,
    max: f32,
) {
    xr_core::net_packet::w_float_q8(packet, value, min, max);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_angle16(packet: *mut XrNetPacket, value: f32) {
    xr_core::net_packet::w_angle16(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_angle8(packet: *mut XrNetPacket, value: f32) {
    xr_core::net_packet::w_angle8(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_dir_raw(packet: *mut XrNetPacket, value: *const f32) {
    xr_core::net_packet::w_dir(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_sdir_raw(packet: *mut XrNetPacket, value: *const f32) {
    xr_core::net_packet::w_sdir(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_stringz_raw(packet: *mut XrNetPacket, value: *const u8) {
    xr_core::net_packet::w_stringz(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_matrix_raw(packet: *mut XrNetPacket, matrix: *const f32) {
    xr_core::net_packet::w_matrix(packet, matrix);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_client_id_raw(packet: *mut XrNetPacket, value: u32) {
    xr_core::net_packet::w_client_id(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_chunk_open8_raw(packet: *mut XrNetPacket, position: *mut u32) {
    xr_core::net_packet::w_chunk_open8(packet, position);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_chunk_close8_raw(packet: *mut XrNetPacket, position: u32) {
    xr_core::net_packet::w_chunk_close8(packet, position);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_chunk_open16_raw(packet: *mut XrNetPacket, position: *mut u32) {
    xr_core::net_packet::w_chunk_open16(packet, position);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_w_chunk_close16_raw(packet: *mut XrNetPacket, position: u32) {
    xr_core::net_packet::w_chunk_close16(packet, position);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_read_start(packet: *mut XrNetPacket) {
    xr_core::net_packet::read_start(packet);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_begin(packet: *mut XrNetPacket, packet_type: *mut u16) -> u32 {
    xr_core::net_packet::r_begin(packet, packet_type)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_seek(packet: *mut XrNetPacket, pos: u32) {
    xr_core::net_packet::r_seek(packet, pos);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_tell(packet: *mut XrNetPacket) -> u32 {
    xr_core::net_packet::r_tell(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_eof(packet: *mut XrNetPacket) -> i32 {
    i32::from(xr_core::net_packet::r_eof(packet))
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_elapsed(packet: *mut XrNetPacket) -> u32 {
    xr_core::net_packet::r_elapsed(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_advance(packet: *mut XrNetPacket, size: u32) {
    xr_core::net_packet::r_advance(packet, size);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_read(packet: *mut XrNetPacket, destination: *mut u8, len: u32) {
    xr_core::net_packet::read(packet, destination, len);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_float_val(packet: *mut XrNetPacket) -> f32 {
    xr_core::net_packet::r_float(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_float_out(packet: *mut XrNetPacket, value: *mut f32) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_float(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_vec3_raw(packet: *mut XrNetPacket, value: *mut f32) {
    xr_core::net_packet::r_vec3(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_vec4_raw(packet: *mut XrNetPacket, value: *mut f32) {
    xr_core::net_packet::r_vec4(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u64_val(packet: *mut XrNetPacket) -> u64 {
    xr_core::net_packet::r_u64(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u64_out(packet: *mut XrNetPacket, value: *mut u64) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_u64(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s64_val(packet: *mut XrNetPacket) -> i64 {
    xr_core::net_packet::r_s64(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s64_out(packet: *mut XrNetPacket, value: *mut i64) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_s64(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u32_val(packet: *mut XrNetPacket) -> u32 {
    xr_core::net_packet::r_u32(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u32_out(packet: *mut XrNetPacket, value: *mut u32) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_u32(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s32_val(packet: *mut XrNetPacket) -> i32 {
    xr_core::net_packet::r_s32(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s32_out(packet: *mut XrNetPacket, value: *mut i32) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_s32(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u16_val(packet: *mut XrNetPacket) -> u16 {
    xr_core::net_packet::r_u16(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u16_out(packet: *mut XrNetPacket, value: *mut u16) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_u16(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s16_val(packet: *mut XrNetPacket) -> i16 {
    xr_core::net_packet::r_s16(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s16_out(packet: *mut XrNetPacket, value: *mut i16) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_s16(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u8_val(packet: *mut XrNetPacket) -> u8 {
    xr_core::net_packet::r_u8(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_u8_out(packet: *mut XrNetPacket, value: *mut u8) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_u8(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s8_val(packet: *mut XrNetPacket) -> i8 {
    xr_core::net_packet::r_s8(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_s8_out(packet: *mut XrNetPacket, value: *mut i8) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_s8(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_float_q16_val(
    packet: *mut XrNetPacket,
    min: f32,
    max: f32,
) -> f32 {
    xr_core::net_packet::r_float_q16(packet, min, max)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_float_q16_out(
    packet: *mut XrNetPacket,
    value: *mut f32,
    min: f32,
    max: f32,
) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_float_q16(packet, min, max);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_float_q8_val(
    packet: *mut XrNetPacket,
    min: f32,
    max: f32,
) -> f32 {
    xr_core::net_packet::r_float_q8(packet, min, max)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_float_q8_out(
    packet: *mut XrNetPacket,
    value: *mut f32,
    min: f32,
    max: f32,
) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_float_q8(packet, min, max);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_angle16_val(packet: *mut XrNetPacket) -> f32 {
    xr_core::net_packet::r_angle16(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_angle16_out(packet: *mut XrNetPacket, value: *mut f32) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_angle16(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_angle8_val(packet: *mut XrNetPacket) -> f32 {
    xr_core::net_packet::r_angle8(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_angle8_out(packet: *mut XrNetPacket, value: *mut f32) {
    if !value.is_null() {
        *value = xr_core::net_packet::r_angle8(packet);
    }
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_dir_raw(packet: *mut XrNetPacket, value: *mut f32) {
    xr_core::net_packet::r_dir(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_sdir_raw(packet: *mut XrNetPacket, value: *mut f32) {
    xr_core::net_packet::r_sdir(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_stringz_buf_raw(packet: *mut XrNetPacket, value: *mut u8) {
    xr_core::net_packet::r_stringz_buf(packet, value);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_stringz_view(packet: *mut XrNetPacket) -> *const u8 {
    xr_core::net_packet::r_stringz_view(packet)
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_skip_stringz_raw(packet: *mut XrNetPacket) {
    xr_core::net_packet::skip_stringz(packet);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_stringz_s_raw(
    packet: *mut XrNetPacket,
    value: *mut u8,
    size: u32,
) {
    xr_core::net_packet::r_stringz_s(packet, value, size);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_matrix_raw(packet: *mut XrNetPacket, matrix: *mut f32) {
    xr_core::net_packet::r_matrix(packet, matrix);
}

#[no_mangle]
pub unsafe extern "C" fn xr_net_r_client_id_raw(packet: *mut XrNetPacket, value: *mut u32) {
    xr_core::net_packet::r_client_id(packet, value);
}
