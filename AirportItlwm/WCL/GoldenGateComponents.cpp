#ifdef ITL_MACOS27

#include <IOKit/IOService.h>
#include <libkern/libkern.h>
#include <libkern/version.h>
#include <mach/kmod.h>
#include <mach/vm_param.h>
#include <sys/errno.h>

class ItlGoldenGateComponents : public IOService {
    OSDeclareDefaultStructors(ItlGoldenGateComponents);
};
OSDefineMetaClassAndStructors(ItlGoldenGateComponents, IOService);

#if __has_include(<ItlGoldenGatePayload.inc>)

#include <sys/dirent.h>
#include <sys/fcntl.h>
#include <sys/mount.h>
#include <sys/proc.h>
#include <sys/ubc.h>
#include <sys/uio.h>
#include <sys/vnode.h>

extern "C" {
void bsdinit_task(void);
void load_init_program(proc_t);
boolean_t ml_set_interrupts_enabled(boolean_t);
vfs_context_t vfs_context_kernel(void);
int vfs_mount_at_path(const char *, const char *, vnode_t, vnode_t, void *, size_t, int, int);
}

namespace {

struct Entry {
    const char *name;
    size_t parent;
    mode_t mode;
    bool directory;
    size_t offset;
    size_t size;
};
struct Bundle {
    const char *path;
    const char *executable;
    const char *name;
    size_t first;
    size_t end;
};
#include <ItlGoldenGatePayload.inc>
#include <ItlGoldenGateKernel.inc>

constexpr char filesystemName[] = "itlwifi27";
constexpr size_t entryCount = sizeof(entries) / sizeof(entries[0]);
vnode_t nodes[entryCount];
int (**vnodeOps)(void *);
struct vfsops filesystem;
vfstable_t filesystemHandle;
Bundle *mounting;
int32_t *initTarget;
int32_t ourTarget;

size_t indexOf(vnode_t node)
{
    return static_cast<const Entry *>(vnode_fsnode(node)) - entries;
}

int getNode(size_t index, vnode_t *result)
{
    const auto node = nodes[index];
    if (!node)
        return ENOENT;
    const int error = vnode_get(node);
    if (!error)
        *result = node;
    return error;
}

int lookup(void *opaque)
{
    auto *args = static_cast<vnop_lookup_args *>(opaque);
    const size_t parent = indexOf(args->a_dvp);
    const auto *component = args->a_cnp;
    const char *name = component->cn_nameptr;
    const size_t length = component->cn_namelen;
    if (length == 1 && name[0] == '.')
        return getNode(parent, args->a_vpp);
    if (length == 2 && name[0] == '.' && name[1] == '.')
        return getNode(entries[parent].parent, args->a_vpp);
    for (size_t i = parent + 1; i < entryCount; ++i)
        if (entries[i].parent == parent && strlen(entries[i].name) == length &&
            memcmp(entries[i].name, name, length) == 0)
            return getNode(i, args->a_vpp);
    return ENOENT;
}

int attributes(void *opaque)
{
    auto *args = static_cast<vnop_getattr_args *>(opaque);
    const size_t index = indexOf(args->a_vp);
    const auto &entry = entries[index];
    auto *attr = args->a_vap;
    const timespec time = {1, 0};
    VATTR_RETURN(attr, va_type, entry.directory ? VDIR : VREG);
    VATTR_RETURN(attr, va_mode, entry.mode);
    VATTR_RETURN(attr, va_uid, 0);
    VATTR_RETURN(attr, va_gid, 0);
    VATTR_RETURN(attr, va_flags, 0);
    VATTR_RETURN(attr, va_nlink, entry.directory ? 2 : 1);
    VATTR_RETURN(attr, va_fileid, index + 2);
    VATTR_RETURN(attr, va_linkid, index + 2);
    VATTR_RETURN(attr, va_parentid, entry.parent + 2);
    VATTR_RETURN(attr, va_data_size, entry.size);
    VATTR_RETURN(attr, va_total_size, entry.size);
    VATTR_RETURN(attr, va_data_alloc, round_page(entry.size));
    VATTR_RETURN(attr, va_total_alloc, round_page(entry.size));
    VATTR_RETURN(attr, va_iosize, PAGE_SIZE);
    VATTR_RETURN(attr, va_create_time, time);
    VATTR_RETURN(attr, va_access_time, time);
    VATTR_RETURN(attr, va_modify_time, time);
    VATTR_RETURN(attr, va_change_time, time);
    VATTR_RETURN(attr, va_fsid, vfs_statfs(vnode_mount(args->a_vp))->f_fsid.val[0]);
    if (VATTR_IS_ACTIVE(attr, va_name) && attr->va_name) {
        strlcpy(attr->va_name, entry.name, NAME_MAX + 1);
        VATTR_SET_SUPPORTED(attr, va_name);
    }
    return 0;
}

size_t bytesAt(const Entry &entry, uint64_t offset, size_t want)
{
    if (offset >= entry.size)
        return 0;
    const size_t left = entry.size - offset;
    return left < want ? left : want;
}

int readFile(void *opaque)
{
    auto *args = static_cast<vnop_read_args *>(opaque);
    const auto &entry = entries[indexOf(args->a_vp)];
    if (entry.directory)
        return EISDIR;
    const off_t offset = uio_offset(args->a_uio);
    const user_ssize_t residual = uio_resid(args->a_uio);
    if (offset < 0 || residual < 0)
        return EINVAL;
    const size_t count = bytesAt(entry, offset, residual);
    if (!count)
        return 0;
    return uiomove(reinterpret_cast<const char *>(payload + entry.offset + offset),
                   static_cast<int>(count), args->a_uio);
}

template <class Dirent>
int fillDirent(Dirent &out, uio_t uio, size_t index, const char *name, unsigned alignment)
{
    const size_t length = strlen(name);
    const size_t size = offsetof(Dirent, d_name) + length + 1;
    out.d_reclen = (size + alignment - 1) & ~(alignment - 1);
    if (uio_resid(uio) < out.d_reclen)
        return ENOBUFS;
    out.d_ino = index + 2;
    out.d_type = entries[index].directory ? DT_DIR : DT_REG;
    out.d_namlen = length;
    memcpy(out.d_name, name, length + 1);
    return uiomove(reinterpret_cast<char *>(&out), out.d_reclen, uio);
}

int readDirectory(void *opaque)
{
    auto *args = static_cast<vnop_readdir_args *>(opaque);
    const auto uio = args->a_uio;
    const auto cursor = uio_offset(uio);
    if (cursor < 0)
        return EINVAL;
    const auto index = indexOf(args->a_vp);
    size_t position = 0;
    if (args->a_eofflag)
        *args->a_eofflag = 0;
    if (args->a_numdirent)
        *args->a_numdirent = 0;
    for (size_t i = 0; i < entryCount + 2; ++i) {
        const size_t child = i == 0 ? index : i == 1 ? entries[index].parent : i - 2;
        if (i >= 2 && (child <= index || entries[child].parent != index))
            continue;
        if (position++ < static_cast<size_t>(cursor))
            continue;
        const char *name = i == 0 ? "." : i == 1 ? ".." : entries[child].name;
        int error;
        if (args->a_flags & VNODE_READDIR_EXTENDED) {
            struct direntry out = {};
            out.d_seekoff = position;
            error = fillDirent(out, uio, child, name, 8);
        } else {
            struct dirent out = {};
            error = fillDirent(out, uio, child, name, 4);
        }
        if (error)
            return error == ENOBUFS ? 0 : error;
        uio_setoffset(uio, position);
        if (args->a_numdirent)
            ++*args->a_numdirent;
    }
    if (args->a_eofflag)
        *args->a_eofflag = 1;
    return 0;
}

int pageIn(void *opaque)
{
    auto *args = static_cast<vnop_pagein_args *>(opaque);
    if (!args->a_pl)
        return EINVAL;
    const auto &entry = entries[indexOf(args->a_vp)];
    vm_offset_t base;
    int error = entry.directory || args->a_f_offset < 0 ? EINVAL : ubc_upl_map(args->a_pl, &base);
    if (!error) {
        auto *out = reinterpret_cast<uint8_t *>(base + args->a_pl_offset);
        const size_t count = bytesAt(entry, args->a_f_offset, args->a_size);
        if (count)
            memcpy(out, payload + entry.offset + args->a_f_offset, count);
        bzero(out + count, args->a_size - count);
        error = ubc_upl_unmap(args->a_pl);
    }
    if (!(args->a_flags & UPL_NOCOMMIT)) {
        if (error)
            ubc_upl_abort_range(args->a_pl, args->a_pl_offset, args->a_size,
                                UPL_ABORT_ERROR | UPL_ABORT_FREE_ON_EMPTY);
        else
            ubc_upl_commit_range(args->a_pl, args->a_pl_offset, args->a_size,
                                 UPL_COMMIT_CLEAR_DIRTY | UPL_COMMIT_FREE_ON_EMPTY);
    }
    return error;
}

int noOp(void *) { return 0; }
int unsupported(void *) { return ENOTSUP; }
int openFile(void *opaque)
{
    return static_cast<vnop_open_args *>(opaque)->a_mode & FWRITE ? EROFS : 0;
}
const vnodeopv_entry_desc operations[] = {
    {&vnop_default_desc, unsupported},
    {&vnop_lookup_desc, lookup}, {&vnop_getattr_desc, attributes},
    {&vnop_open_desc, openFile}, {&vnop_close_desc, noOp},
    {&vnop_read_desc, readFile}, {&vnop_readdir_desc, readDirectory},
    {&vnop_mmap_desc, noOp}, {&vnop_pagein_desc, pageIn},
    {&vnop_inactive_desc, noOp}, {&vnop_reclaim_desc, noOp}, {&vnop_fsync_desc, noOp},
    {nullptr, nullptr}
};
vnodeopv_desc vnodeTable = {&vnodeOps, operations};
vnodeopv_desc *tables[] = {&vnodeTable, nullptr};

void releaseNodes(mount_t mount, const Bundle &bundle)
{
    for (size_t i = bundle.end; i > bundle.first; --i) {
        if (auto node = nodes[i - 1]) {
            nodes[i - 1] = nullptr;
            vnode_rele(node);
        }
    }
    vflush(mount, nullptr, FORCECLOSE);
    vfs_setfsprivate(mount, nullptr);
}

int mountBundle(mount_t mount, vnode_t device, user_addr_t data, vfs_context_t context)
{
    auto *bundle = mounting;
    if (!bundle || device || data || context != vfs_context_kernel() ||
        strcmp(vfs_statfs(mount)->f_mntonname, bundle->path) != 0 ||
        !vfs_isrdonly(mount) || nodes[bundle->first])
        return EINVAL;

    vfs_setfsprivate(mount, bundle);
    for (size_t i = bundle->first; i < bundle->end; ++i) {
        const auto &entry = entries[i];
        const bool isRoot = i == bundle->first;
        vnode_fsparam param = {};
        param.vnfs_mp = mount;
        param.vnfs_vtype = entry.directory ? VDIR : VREG;
        param.vnfs_str = filesystemName;
        param.vnfs_dvp = isRoot ? nullptr : nodes[entry.parent];
        param.vnfs_fsnode = const_cast<Entry *>(&entry);
        param.vnfs_vops = vnodeOps;
        param.vnfs_markroot = isRoot;
        param.vnfs_filesize = entry.size;
        vnode_t node;
        int error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &param, &node);
        if (!error) {
            error = vnode_ref(node);
            if (error) {
                vnode_recycle(node);
            } else {
                nodes[i] = node;
                if (!isRoot)
                    vnode_update_identity(node, param.vnfs_dvp, entry.name,
                                          static_cast<int>(strlen(entry.name)), 0, VNODE_UPDATE_NAME);
            }
            vnode_put(node);
        }
        if (error) {
            releaseNodes(mount, *bundle);
            return error;
        }
    }
    vfs_getnewfsid(mount);
    return 0;
}

int unmountBundle(mount_t mount, int flags, vfs_context_t)
{
    if (!(flags & MNT_FORCE))
        return EBUSY;
    const auto *bundle = static_cast<const Bundle *>(vfs_fsprivate(mount));
    if (bundle)
        releaseNodes(mount, *bundle);
    return 0;
}

int rootNode(mount_t mount, vnode_t *node, vfs_context_t)
{
    const auto *bundle = static_cast<const Bundle *>(vfs_fsprivate(mount));
    return bundle ? getNode(bundle->first, node) : ENOENT;
}

int filesystemAttributes(mount_t mount, vfs_attr *attr, vfs_context_t)
{
    const auto *bundle = static_cast<const Bundle *>(vfs_fsprivate(mount));
    if (!bundle)
        return ENOENT;
    const auto &last = entries[bundle->end - 1];
    const size_t bytes = last.offset + last.size - entries[bundle->first].offset;
    VFSATTR_RETURN(attr, f_bsize, PAGE_SIZE);
    VFSATTR_RETURN(attr, f_iosize, PAGE_SIZE);
    VFSATTR_RETURN(attr, f_blocks, atop(round_page(bytes)));
    VFSATTR_RETURN(attr, f_bfree, 0);
    VFSATTR_RETURN(attr, f_bavail, 0);
    VFSATTR_RETURN(attr, f_files, bundle->end - bundle->first);
    VFSATTR_RETURN(attr, f_ffree, 0);
    return 0;
}

using KernelMount = int (*)(const char *, vnode_t, vnode_t, const char *,
                            void *, int, uint32_t, vfs_context_t);

#include "GoldenGateLayout.hpp"

extern "C" struct mach_header_64 _mh_execute_header;
extern "C" void *getsectdatafromheader(struct mach_header_64 *, const char *, const char *, unsigned long *);

GoldenGateText kernelText()
{
    unsigned long size = 0;
    auto *text = getsectdatafromheader(&_mh_execute_header, "__TEXT", "__text", &size);
    return {reinterpret_cast<uintptr_t>(text), size};
}

KernelMount validatedMountRoutine()
{
    return reinterpret_cast<KernelMount>(kernelText().mountRoutine(reinterpret_cast<uintptr_t>(vfs_mount_at_path),
        reinterpret_cast<uintptr_t>(strcmp), reinterpret_cast<uintptr_t>(bzero)));
}

void mountBeforeLaunchd()
{
    const auto kernelMount = validatedMountRoutine();
    const auto context = vfs_context_kernel();
    if (!kernelMount || !context)
        return;
    filesystem.vfs_mount = mountBundle;
    filesystem.vfs_unmount = unmountBundle;
    filesystem.vfs_root = rootNode;
    filesystem.vfs_getattr = filesystemAttributes;
    vfs_fsentry entry = {};
    entry.vfe_vfsops = &filesystem;
    entry.vfe_vopcnt = 1;
    entry.vfe_opvdescs = tables;
    strlcpy(entry.vfe_fsname, filesystemName, sizeof(entry.vfe_fsname));
    entry.vfe_flags = VFS_TBLTHREADSAFE | VFS_TBLNOTYPENUM | VFS_TBLLOCALVOL |
        VFS_TBL64BITREADY | VFS_TBLGENERICMNTARGS | VFS_TBLREADDIR_EXTENDED;
    const int error = vfs_fsadd(&entry, &filesystemHandle);
    if (error) {
        printf("itlwm: GoldenGate overlay registration error %d\n", error);
        return;
    }

    bool mounted = false;
    for (auto &bundle : bundles) {
        mounting = &bundle;
        int result = kernelMount(filesystemName, nullptr, nullptr, bundle.path, nullptr,
            MNT_RDONLY | MNT_NOSUID | MNT_NODEV | MNT_DONTBROWSE, 0, context);
        mounting = nullptr;
        if (!result) {
            mounted = true;
            vnode_t executable;
            result = vnode_lookup(bundle.executable, 0, &executable, context);
            if (!result) {
                if (!vnode_isreg(executable) || vfs_fsprivate(vnode_mount(executable)) != &bundle)
                    result = ENOEXEC;
                vnode_put(executable);
            }
        }
        printf("itlwm: GoldenGate %s overlay before launchd %s (%d)\n", bundle.name,
               result ? "unavailable" : "mounted", result);
    }
    if (!mounted && !vfs_fsremove(filesystemHandle))
        filesystemHandle = nullptr;
}

bool redirectInit(int32_t expected, int32_t replacement)
{
    const auto interrupts = ml_set_interrupts_enabled(false);
    uintptr_t cr0;
    asm volatile("mov %%cr0, %0" : "=r"(cr0) :: "memory");
    asm volatile("mov %0, %%cr0" :: "r"(cr0 & ~(uintptr_t(1) << 16)) : "memory");
    const bool changed = __atomic_compare_exchange_n(initTarget, &expected, replacement,
        false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    asm volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");
    ml_set_interrupts_enabled(interrupts);
    return changed;
}

int32_t originalTarget;

void loadInitWithComponents(proc_t process)
{
    if (redirectInit(ourTarget, originalTarget)) {
        initTarget = nullptr;
        if (proc_pid(process) == 1)
            mountBeforeLaunchd();
    }
    load_init_program(process);
}

void prepareComponents()
{
    if (version_major != 27 || version_minor != 2)
        return;
    if (auto root = vfs_rootvnode()) {
        vnode_put(root);
        printf("itlwm: GoldenGate overlay loaded after root mount\n");
        return;
    }
    const auto load = reinterpret_cast<uintptr_t>(load_init_program);
    const auto operand = kernelText().initOperand(reinterpret_cast<uintptr_t>(bsdinit_task), load);
    if (!operand || !validatedMountRoutine()) {
        printf("itlwm: GoldenGate overlay kernel ABI mismatch\n");
        return;
    }
    const auto next = operand + sizeof(int32_t);
    const auto replacement = static_cast<intptr_t>(reinterpret_cast<uintptr_t>(loadInitWithComponents) - next);
    if (replacement != static_cast<int32_t>(replacement)) {
        printf("itlwm: GoldenGate overlay init call out of range\n");
        return;
    }
    // Replace just the aligned displacement of bsdinit_task's call to launchd.
    initTarget = reinterpret_cast<int32_t *>(operand);
    originalTarget = static_cast<int32_t>(load - next);
    ourTarget = static_cast<int32_t>(replacement);
    if (!redirectInit(originalTarget, ourTarget)) {
        initTarget = nullptr;
        printf("itlwm: GoldenGate overlay could not arm init call\n");
    }
}

} // namespace
#endif

kern_return_t itlGoldenGateStart(kmod_info_t *, void *)
{
#if __has_include(<ItlGoldenGatePayload.inc>)
    prepareComponents();
#endif
    return KERN_SUCCESS;
}

kern_return_t itlGoldenGateStop(kmod_info_t *, void *)
{
#if __has_include(<ItlGoldenGatePayload.inc>)
    if (initTarget || filesystemHandle)
        return KERN_FAILURE;
#endif
    return KERN_SUCCESS;
}

#endif
