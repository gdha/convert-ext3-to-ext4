/*
 * Program: convert-ext3-to-ext4.c
 * Purpose: With the help of 'rear mountonly' (after booting via the ReaR ISO image)
 *          we will convert all available EXT3 file systems to EXT4 type, incl.
 *          the boot device.
 * Written by Gratien D'haese
 * E-mail: gratien.dhaese@gmail.com
 * Date: 21/May/2026
 * Version: 2.1
 *
 * Compile: gcc -Wall -O2 -o convert-ext3-to-ext4 convert-ext3-to-ext4.c
 * Usage:   Run as root in ReaR rescue mode after executing 'rear -v mountonly'
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <mntent.h>
#include <errno.h>
#include <sys/mount.h>

#define VERSION "2.1"

#define MAX_FS 128
#define MAX_PATH 512
#define MNT_LOCAL "/mnt/local"
#define FSTAB_PATH "/mnt/local/etc/fstab"
#define MOUNTME_PATH "/tmp/mountme"
#define TUNE2FS "/usr/sbin/tune2fs"
#define FSCK_EXT2 "/usr/sbin/fsck.ext2"

/* Structure to hold filesystem entry */
struct fs_entry {
    char mountpoint[MAX_PATH];  /* e.g. /mnt/local/var */
    char device[MAX_PATH];      /* e.g. /dev/mapper/vg00-lv_var */
};

/* Global arrays for ext3 and ext4 filesystems */
static struct fs_entry ext3_fs[MAX_FS];
static int ext3_count = 0;
static struct fs_entry ext4_fs[MAX_FS];
static int ext4_count = 0;

/* Forward declarations */
static int run_command(const char *cmd);
static int run_command_output(const char *cmd, char *output, size_t output_size);
static int collect_mounted_fs(const char *fstype, struct fs_entry *entries, int *count);
static int convert_device(const char *device);
static int fsck_device(const char *device);
static int update_fstab(const char *mountpoint);
static int resolve_boot_device(char *boot_device, size_t size);
static void write_mountme_header(FILE *fp);
static void reverse_entries(struct fs_entry *entries, int count);
static int file_exists(const char *path);
static int confirm_continue(const char *message);

/*
 * Execute a shell command and return exit status.
 */
static int run_command(const char *cmd)
{
    int status = system(cmd);
    if (status == -1) {
        fprintf(stderr, "ERROR: Failed to execute: %s\n", cmd);
        return -1;
    }
    return WEXITSTATUS(status);
}

/*
 * Execute a command and capture its stdout output.
 */
static int run_command_output(const char *cmd, char *output, size_t output_size)
{
    FILE *fp;

    fp = popen(cmd, "r");
    if (fp == NULL) {
        fprintf(stderr, "ERROR: popen failed for: %s\n", cmd);
        return -1;
    }

    output[0] = '\0';
    size_t total = 0;
    while (fgets(output + total, (int)(output_size - total), fp) != NULL) {
        total = strlen(output);
        if (total >= output_size - 1)
            break;
    }

    int status = pclose(fp);
    return WEXITSTATUS(status);
}

/*
 * Check if a file exists.
 */
static int file_exists(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0);
}

/*
 * Ask user for confirmation. Returns 1 if user wants to continue, 0 otherwise.
 */
static int confirm_continue(const char *message)
{
    char buf[16];
    printf("%s\n", message);
    printf("Press any key to continue, or Control-C to exit.\n");
    if (fgets(buf, sizeof(buf), stdin) == NULL)
        return 0;
    return 1;
}

/*
 * Collect mounted filesystems of a given type from /proc/mounts.
 * Only entries starting with '/' (real devices) are collected.
 */
static int collect_mounted_fs(const char *fstype, struct fs_entry *entries, int *count)
{
    FILE *fp;
    struct mntent *mnt;

    *count = 0;

    fp = setmntent("/proc/mounts", "r");
    if (fp == NULL) {
        fprintf(stderr, "ERROR: Cannot open /proc/mounts: %s\n", strerror(errno));
        return -1;
    }

    while ((mnt = getmntent(fp)) != NULL) {
        if (mnt->mnt_fsname[0] != '/')
            continue;
        if (strcmp(mnt->mnt_type, fstype) != 0)
            continue;
        if (*count >= MAX_FS) {
            fprintf(stderr, "WARNING: Too many %s filesystems (max %d)\n", fstype, MAX_FS);
            break;
        }
        strncpy(entries[*count].device, mnt->mnt_fsname, MAX_PATH - 1);
        entries[*count].device[MAX_PATH - 1] = '\0';
        strncpy(entries[*count].mountpoint, mnt->mnt_dir, MAX_PATH - 1);
        entries[*count].mountpoint[MAX_PATH - 1] = '\0';
        (*count)++;
    }

    endmntent(fp);
    return 0;
}

/*
 * Reverse the order of filesystem entries (for proper unmount ordering).
 */
static void reverse_entries(struct fs_entry *entries, int count)
{
    struct fs_entry tmp;
    int i, j;

    for (i = 0, j = count - 1; i < j; i++, j--) {
        tmp = entries[i];
        entries[i] = entries[j];
        entries[j] = tmp;
    }
}

/*
 * Run tune2fs to enable ext4 features on a device.
 * Returns 0 on success, non-zero on failure.
 */
static int convert_device(const char *device)
{
    char cmd[MAX_PATH * 2];
    int rc;

    printf("* Convert EXT3 to EXT4 on device %s\n", device);
    snprintf(cmd, sizeof(cmd), "%s -O extents,uninit_bg,dir_index %s", TUNE2FS, device);
    rc = run_command(cmd);
    if (rc != 0) {
        fprintf(stderr, "ERROR: tune2fs failed on %s (exit code %d)\n", device, rc);
    }
    return rc;
}

/*
 * Run fsck on a device.
 * Returns 0 on success, non-zero on failure.
 */
static int fsck_device(const char *device)
{
    char cmd[MAX_PATH * 2];
    int rc;

    printf("* Perform a file system check on %s\n", device);
    snprintf(cmd, sizeof(cmd), "%s -y -fD %s", FSCK_EXT2, device);
    rc = run_command(cmd);
    if (rc != 0 && rc != 1) {
        /* fsck returns 1 if errors were corrected, which is acceptable */
        fprintf(stderr, "ERROR: fsck failed on %s (exit code %d)\n", device, rc);
        return rc;
    }
    return 0;
}

/*
 * Update /mnt/local/etc/fstab: change ext3 to ext4 for a given mountpoint.
 * The mountpoint passed in is the full path (e.g. /mnt/local/var),
 * but fstab contains the real path (e.g. /var).
 */
static int update_fstab(const char *mountpoint)
{
    char real_mp[MAX_PATH];
    char cmd[MAX_PATH * 4];
    const char *prefix = MNT_LOCAL;
    size_t prefix_len = strlen(prefix);

    /* Strip /mnt/local prefix to get the real mountpoint */
    if (strncmp(mountpoint, prefix, prefix_len) == 0) {
        const char *rest = mountpoint + prefix_len;
        if (rest[0] == '\0') {
            /* This is the root filesystem */
            strcpy(real_mp, "/");
        } else {
            snprintf(real_mp, sizeof(real_mp), "%s", rest);
        }
    } else {
        snprintf(real_mp, sizeof(real_mp), "%s", mountpoint);
    }

    printf("* Change FStype to ext4 of File System %s in %s\n", real_mp, FSTAB_PATH);

    /* Use sed to replace ext3 with ext4 on the line matching this mountpoint */
    /* Escape forward slashes for sed */
    char escaped_mp[MAX_PATH * 2];
    size_t j = 0;
    for (size_t i = 0; real_mp[i] != '\0' && j < sizeof(escaped_mp) - 2; i++) {
        if (real_mp[i] == '/') {
            escaped_mp[j++] = '\\';
        }
        escaped_mp[j++] = real_mp[i];
    }
    escaped_mp[j] = '\0';

    /* For root FS, match lines with ' / ' pattern; for others match the mountpoint */
    if (strcmp(real_mp, "/") == 0) {
        snprintf(cmd, sizeof(cmd),
                 "sed -i -e '/[ \\t]\\/ [ \\t]/s/ext3/ext4/' %s", FSTAB_PATH);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "sed -i -e '/%s /s/ext3/ext4/' %s", escaped_mp, FSTAB_PATH);
    }

    return run_command(cmd);
}

/*
 * Resolve the boot device. If fstab uses UUID=, resolve it via blkid.
 */
static int resolve_boot_device(char *boot_device, size_t size)
{
    char cmd[MAX_PATH * 2];
    char output[MAX_PATH];
    char uuid[128];

    /* Get the boot device from fstab */
    snprintf(cmd, sizeof(cmd),
             "grep '/boot' %s | awk '{print $1}'", FSTAB_PATH);
    if (run_command_output(cmd, output, sizeof(output)) != 0) {
        return -1;
    }

    /* Strip trailing newline */
    output[strcspn(output, "\n")] = '\0';

    if (strlen(output) == 0) {
        fprintf(stderr, "WARNING: No /boot entry found in fstab\n");
        return -1;
    }

    /* Check if it's a UUID reference */
    if (strncmp(output, "UUID=", 5) == 0) {
        snprintf(uuid, sizeof(uuid), "%.127s", output + 5);

        snprintf(cmd, sizeof(cmd), "blkid | grep '%s' | cut -d: -f1", uuid);
        if (run_command_output(cmd, boot_device, size) != 0) {
            return -1;
        }
        boot_device[strcspn(boot_device, "\n")] = '\0';
    } else {
        snprintf(boot_device, size, "%s", output);
    }

    return 0;
}

/*
 * Write the header of the /tmp/mountme script.
 */
static void write_mountme_header(FILE *fp)
{
    fprintf(fp, "#!/bin/bash\n");
    fprintf(fp, "# Auto-generated mount script for re-mounting converted filesystems\n");
    fprintf(fp, "# We must make sure that /mnt/local is mounted first!\n");
    fprintf(fp, "mount /dev/mapper/vg00-lv_root /mnt/local\n");
    fprintf(fp, "mount -t proc none /mnt/local/proc\n");
    fprintf(fp, "mount -t sysfs sys /mnt/local/sys\n");
    fprintf(fp, "mount -o bind /dev /mnt/local/dev\n");
    fprintf(fp, "mount -t tmpfs tmpfs /mnt/local/run\n");
}

int main(void)
{
    FILE *mountme_fp = NULL;
    char boot_device[MAX_PATH] = "";
    int boot_is_ext3 = 0;
    int root_index = -1;
    int rc;

    printf("\n");
    printf("****************************************************************************************\n");
    printf("*   Program: convert-ext3-to-ext4                                                      *\n");
    printf("*   Purpose: With the help of 'rear mountonly' (after booting via the ReaR ISO image)  *\n");
    printf("*   -------  we will convert all available EXT3 file systems to EXT4 type, incl.       *\n");
    printf("*            the boot device.                                                          *\n");
    printf("*   Written by Gratien D'haese                                                         *\n");
    printf("*   Version: %s (C rewrite)                                                           *\n", VERSION);
    printf("****************************************************************************************\n");
    printf("\n");

    /* Check if running as root */
    if (getuid() != 0) {
        fprintf(stderr, "ERROR - you are not the 'root' user!\n");
        return 1;
    }

    /* Check if in ReaR rescue mode */
    if (!file_exists("/etc/rear-release")) {
        fprintf(stderr, "ERROR - you are not in ReaR rescue mode\n");
        return 1;
    }

    if (!confirm_continue("Did you already run 'rear -v mountonly'?")) {
        return 1;
    }

    /* Check if fstab is accessible */
    if (!file_exists(FSTAB_PATH)) {
        fprintf(stderr, "ERROR: File %s not present. Aborting.\n", FSTAB_PATH);
        fprintf(stderr, "-----  Did you run 'rear -v mountonly'?\n");
        return 1;
    }

    /* Backup fstab */
    {
        char cmd[MAX_PATH * 2];
        snprintf(cmd, sizeof(cmd), "cp %s %s.$(date +%%F)", FSTAB_PATH, FSTAB_PATH);
        run_command(cmd);
    }

    /* Collect ext3 and ext4 mounted filesystems */
    if (collect_mounted_fs("ext3", ext3_fs, &ext3_count) != 0) {
        fprintf(stderr, "ERROR: Failed to collect ext3 filesystems\n");
        return 1;
    }

    if (collect_mounted_fs("ext4", ext4_fs, &ext4_count) != 0) {
        fprintf(stderr, "ERROR: Failed to collect ext4 filesystems\n");
        return 1;
    }

    if (ext3_count == 0) {
        printf("INFO: No ext3 file systems present - aborting script.\n");
        return 1;
    }

    printf("Found %d ext3 filesystem(s) and %d ext4 filesystem(s)\n\n",
           ext3_count, ext4_count);

    /* Reverse ext3 entries for proper unmount order (deepest paths first) */
    reverse_entries(ext3_fs, ext3_count);

    /* Open /tmp/mountme for writing */
    mountme_fp = fopen(MOUNTME_PATH, "w");
    if (mountme_fp == NULL) {
        fprintf(stderr, "ERROR: Cannot create %s: %s\n", MOUNTME_PATH, strerror(errno));
        return 1;
    }
    write_mountme_header(mountme_fp);

    /* Add existing ext4 filesystems to mountme */
    if (ext4_count > 0) {
        fprintf(mountme_fp, "# Existing ext4 filesystems\n");
        /* Reverse ext4 for proper mount order (shallowest first) */
        struct fs_entry ext4_ordered[MAX_FS];
        memcpy(ext4_ordered, ext4_fs, sizeof(struct fs_entry) * (size_t)ext4_count);
        reverse_entries(ext4_ordered, ext4_count);
        for (int i = 0; i < ext4_count; i++) {
            fprintf(mountme_fp, "mount %s %s\n",
                    ext4_ordered[i].device, ext4_ordered[i].mountpoint);
        }
    }

    fprintf(mountme_fp, "# Below are the converted ext3 FS to ext4\n");

    /* Resolve boot device */
    if (resolve_boot_device(boot_device, sizeof(boot_device)) == 0) {
        /* Check if /boot is among ext3 filesystems */
        for (int i = 0; i < ext3_count; i++) {
            if (strstr(ext3_fs[i].mountpoint, "/boot") != NULL) {
                boot_is_ext3 = 1;
                break;
            }
        }
    }

    /* Handle boot device first if it's ext3 */
    if (boot_is_ext3 && strlen(boot_device) > 0) {
        printf("------------------------------------------------------\n");
        printf("Converting boot device %s on file system /mnt/local/boot\n", boot_device);

        rc = umount(MNT_LOCAL "/boot");
        if (rc != 0) {
            fprintf(stderr, "ERROR: Could not unmount /mnt/local/boot: %s\n", strerror(errno));
        } else {
            rc = convert_device(boot_device);
            if (rc == 0) {
                rc = fsck_device(boot_device);
            }
            if (rc == 0) {
                /* Update fstab for /boot */
                char cmd[MAX_PATH * 2];
                snprintf(cmd, sizeof(cmd), "sed -i -e '/boot/s/ext3/ext4/' %s", FSTAB_PATH);
                run_command(cmd);
            }
        }
    }

    /* Unmount all filesystems under /mnt/local */
    printf("\nPerform unmount of all filesystems under %s\n", MNT_LOCAL);
    run_command("umount -a 2>/dev/null");
    run_command("umount " MNT_LOCAL "/run " MNT_LOCAL "/dev "
                MNT_LOCAL "/proc " MNT_LOCAL "/sys 2>/dev/null");

    /* Convert each ext3 filesystem */
    for (int i = 0; i < ext3_count; i++) {
        const char *fs = ext3_fs[i].mountpoint;
        const char *dev = ext3_fs[i].device;

        /* Skip /mnt/local (root) — handle it last */
        if (strcmp(fs, MNT_LOCAL) == 0) {
            root_index = i;
            continue;
        }

        /* Skip /boot — already handled above */
        if (strcmp(fs, MNT_LOCAL "/boot") == 0) {
            fprintf(mountme_fp, "mount %s %s\n", dev, fs);
            continue;
        }

        printf("------------------------------------------------------\n");
        printf("*** Converting device %s on file system %s\n\n", dev, fs);

        rc = convert_device(dev);
        if (rc != 0) {
            fprintf(stderr, "WARNING: Skipping fsck for %s due to tune2fs failure\n", dev);
            continue;
        }

        sleep(1);
        rc = fsck_device(dev);
        if (rc != 0) {
            fprintf(stderr, "WARNING: fsck reported issues on %s\n", dev);
        }

        /* Add to mountme script */
        fprintf(mountme_fp, "mount %s %s\n", dev, fs);

        /* Update fstab */
        update_fstab(fs);

        sleep(1);
        printf("\n");
    }

    /* Handle root filesystem last */
    printf("------------------------------------------------------\n");
    printf("*** Dealing with %s (root filesystem)\n", MNT_LOCAL);

    run_command("umount " MNT_LOCAL "/proc " MNT_LOCAL "/sys 2>/dev/null");

    rc = umount(MNT_LOCAL);
    if (rc != 0) {
        fprintf(stderr, "ERROR: Could not unmount %s: %s\n", MNT_LOCAL, strerror(errno));
        fprintf(stderr, "       Root filesystem conversion skipped!\n");
    } else {
        if (root_index >= 0) {
            const char *root_dev = ext3_fs[root_index].device;
            printf("* Converting %s now\n", MNT_LOCAL);

            rc = convert_device(root_dev);
            if (rc == 0) {
                rc = fsck_device(root_dev);
            }
            if (rc == 0) {
                /* We need to remount to edit fstab */
                char cmd[MAX_PATH];
                snprintf(cmd, sizeof(cmd), "mount %s %s", root_dev, MNT_LOCAL);
                run_command(cmd);
                update_fstab(MNT_LOCAL);
                umount(MNT_LOCAL);
            }
        } else {
            printf("INFO: Root filesystem was not ext3, skipping.\n");
        }
    }

    fclose(mountme_fp);

    /* Make mountme executable */
    chmod(MOUNTME_PATH, 0755);

    /* Re-mount all converted filesystems */
    printf("\n*** Remounting all file systems with EXT4\n");
    run_command("bash " MOUNTME_PATH " 2>/dev/null");
    /* Run twice more to handle nested mountpoints */
    run_command("bash " MOUNTME_PATH " 2>/dev/null");
    run_command("bash " MOUNTME_PATH " 2>/dev/null");

    /* Show proof */
    printf("\n*** Proof that file systems are now mounted as EXT4\n");
    run_command("mount -v | grep ext4");

    printf("\n--------------------------------------------------------------\n");
    printf("Do not forget to double check %s!\n", FSTAB_PATH);
    printf("File system(s) still defined as ext3 in %s:\n", FSTAB_PATH);
    {
        char cmd[MAX_PATH * 2];
        snprintf(cmd, sizeof(cmd), "grep --color=never ext3 %s", FSTAB_PATH);
        printf("\033[1;31m");  /* Set text color to bold red */
        run_command(cmd);
        printf("\033[0m");     /* Reset text color to default */
    }
    printf("\n");
    printf("Temporary helper file: %s\n", MOUNTME_PATH);
    printf("Done.\n");

    return 0;
}
