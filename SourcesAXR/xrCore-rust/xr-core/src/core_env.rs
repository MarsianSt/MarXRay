use crate::text;

#[cfg(windows)]
unsafe extern "system" {
    fn GetCommandLineA() -> *const u8;
    fn GetModuleHandleA(name: *const u8) -> *mut std::ffi::c_void;
    fn GetModuleFileNameA(module: *mut std::ffi::c_void, filename: *mut u8, size: u32) -> u32;
    fn GetCurrentDirectoryA(size: u32, buffer: *mut u8) -> u32;
    fn GetUserNameA(buffer: *mut u8, size: *mut u32) -> i32;
    fn GetComputerNameA(buffer: *mut u8, size: *mut u32) -> i32;
    fn RaiseException(code: u32, flags: u32, args: u32, arguments: *const usize);
}

const MS_VC_EXCEPTION: u32 = 0x406D1388;

unsafe fn write_bytes(src: &[u8], dest: *mut u8, capacity: usize) -> usize {
    if dest.is_null() || capacity == 0 {
        return 0;
    }
    let count = src.len().min(capacity - 1);
    if count != 0 {
        std::ptr::copy_nonoverlapping(src.as_ptr(), dest, count);
    }
    *dest.add(count) = 0;
    count
}

unsafe fn write_cstr(src: *const u8, dest: *mut u8, capacity: usize) -> usize {
    if dest.is_null() || capacity == 0 {
        return 0;
    }
    let mut count = 0usize;
    if !src.is_null() {
        while count + 1 < capacity {
            let byte = *src.add(count);
            if byte == 0 {
                break;
            }
            *dest.add(count) = byte;
            count += 1;
        }
    }
    *dest.add(count) = 0;
    count
}

#[cfg(windows)]
unsafe fn query_user_name(buffer: *mut u8, capacity: usize) {
    let mut size = capacity as u32;
    if GetUserNameA(buffer, &mut size) == 0 || size == 0 || size as usize > capacity {
        write_bytes(&[], buffer, capacity);
    } else {
        *buffer.add(size as usize - 1) = 0;
    }
}

#[cfg(windows)]
unsafe fn query_computer_name(buffer: *mut u8, capacity: usize) {
    let mut size = capacity as u32;
    if GetComputerNameA(buffer, &mut size) == 0 || size == 0 || size as usize > capacity {
        write_bytes(&[], buffer, capacity);
    } else {
        *buffer.add(size as usize - 1) = 0;
    }
}

#[cfg(windows)]
#[no_mangle]
pub unsafe extern "C" fn xr_core_collect_environment(
    params: *mut u8,
    params_capacity: usize,
    application_path: *mut u8,
    application_path_capacity: usize,
    working_path: *mut u8,
    working_path_capacity: usize,
    user_name: *mut u8,
    user_name_capacity: usize,
    comp_name: *mut u8,
    comp_name_capacity: usize,
) {
    let params_len = write_cstr(GetCommandLineA(), params, params_capacity);
    if !params.is_null() && params_len != 0 {
        text::lower_ascii_in_place(std::slice::from_raw_parts_mut(params, params_len));
    }

    let mut module = [0u8; 1024];
    let module_len = GetModuleFileNameA(
        GetModuleHandleA(b"xrCore.dll\0".as_ptr()),
        module.as_mut_ptr(),
        module.len() as u32,
    ) as usize;
    let module_len = module_len.min(module.len());
    let split = text::split_filename(&module[..module_len]);
    let directory = if split < module_len { split + 1 } else { 0 };
    write_bytes(
        &module[..directory],
        application_path,
        application_path_capacity,
    );

    let working_len = GetCurrentDirectoryA(working_path_capacity as u32, working_path) as usize;
    if working_len == 0 || working_len >= working_path_capacity {
        write_bytes(&[], working_path, working_path_capacity);
    }

    query_user_name(user_name, user_name_capacity);
    query_computer_name(comp_name, comp_name_capacity);
}

#[cfg(windows)]
#[repr(C)]
struct ThreadNameInfo {
    thread_type: u32,
    name: *const u8,
    thread_id: u32,
    flags: u32,
}

#[cfg(windows)]
#[no_mangle]
pub unsafe extern "C" fn xr_thread_set_name_id(thread_id: u32, name: *const u8) {
    if name.is_null() {
        return;
    }
    let info = ThreadNameInfo {
        thread_type: 0x1000,
        name,
        thread_id,
        flags: 0,
    };
    RaiseException(
        MS_VC_EXCEPTION,
        0,
        (std::mem::size_of::<ThreadNameInfo>() / std::mem::size_of::<usize>()) as u32,
        &info as *const ThreadNameInfo as *const usize,
    );
}

#[cfg(not(windows))]
#[no_mangle]
pub unsafe extern "C" fn xr_core_collect_environment(
    params: *mut u8,
    params_capacity: usize,
    application_path: *mut u8,
    application_path_capacity: usize,
    working_path: *mut u8,
    working_path_capacity: usize,
    user_name: *mut u8,
    user_name_capacity: usize,
    comp_name: *mut u8,
    comp_name_capacity: usize,
) {
    let command_line = std::env::args_os()
        .map(|arg| arg.to_string_lossy().into_owned())
        .collect::<Vec<_>>()
        .join(" ");
    let mut params_bytes = command_line.into_bytes();
    text::lower_ascii_in_place(&mut params_bytes);
    write_bytes(&params_bytes, params, params_capacity);

    let executable = std::env::current_exe().ok();
    let mut application = executable
        .as_ref()
        .and_then(|path| path.parent())
        .map(|path| path.to_string_lossy().into_owned())
        .unwrap_or_default()
        .into_bytes();
    if !application.is_empty() {
        application.push(std::path::MAIN_SEPARATOR as u8);
    }
    write_bytes(&application, application_path, application_path_capacity);

    let working = std::env::current_dir()
        .map(|path| path.to_string_lossy().into_owned())
        .unwrap_or_default()
        .into_bytes();
    write_bytes(&working, working_path, working_path_capacity);

    let user = std::env::var("USER")
        .or_else(|_| std::env::var("USERNAME"))
        .unwrap_or_default()
        .into_bytes();
    write_bytes(&user, user_name, user_name_capacity);

    let computer = std::env::var("HOSTNAME")
        .unwrap_or_else(|_| "android".to_string())
        .into_bytes();
    write_bytes(&computer, comp_name, comp_name_capacity);
}

#[cfg(not(windows))]
#[no_mangle]
pub unsafe extern "C" fn xr_thread_set_name_id(_thread_id: u32, _name: *const u8) {}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn collects_environment_values() {
        let mut params = [0u8; 512];
        let mut application_path = [0u8; 260];
        let mut working_path = [0u8; 260];
        let mut user_name = [0u8; 64];
        let mut comp_name = [0u8; 64];
        unsafe {
            xr_core_collect_environment(
                params.as_mut_ptr(),
                params.len(),
                application_path.as_mut_ptr(),
                application_path.len(),
                working_path.as_mut_ptr(),
                working_path.len(),
                user_name.as_mut_ptr(),
                user_name.len(),
                comp_name.as_mut_ptr(),
                comp_name.len(),
            );
        }
        assert!(params[0] != 0);
        assert!(application_path[0] != 0);
        assert!(working_path[0] != 0);
        assert!(user_name[0] != 0);
        assert!(comp_name[0] != 0);
    }

    #[test]
    fn writes_truncated_c_strings() {
        let mut buffer = [0xFFu8; 4];
        unsafe {
            let written = write_cstr(b"abcdef\0".as_ptr(), buffer.as_mut_ptr(), buffer.len());
            assert_eq!(written, 3);
        }
        assert_eq!(&buffer, b"abc\0");
    }
}
