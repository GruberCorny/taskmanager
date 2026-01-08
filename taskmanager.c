#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ncurses.h>
#include <dirent.h>
#include <time.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include <sys/types.h>
#include <pwd.h>
#include <signal.h>
#include <libproc.h>

#define MAX_PROCESSES 1000
#define REFRESH_RATE 1 // Sekunden

typedef struct
{
    pid_t pid;
    char name[256];
    char user[32];
    double cpu_percent;
    unsigned long mem_kb;
    char state;
} Process;

Process processes[MAX_PROCESSES];
int process_count = 0;

typedef struct
{
    double cpu_usage;
    unsigned long total_mem;
    unsigned long used_mem;
    unsigned long free_mem;
    int cpu_count;
} SystemInfo;

SystemInfo sys_info;

char command_buffer[256] = "";
int command_mode = 1;
char status_message[256] = "";
time_t status_time = 0;
int status_sticky = 0;

void to_lower(char *str)
{
    for (int i = 0; str[i]; i++)
    {
        if (str[i] >= 'A' && str[i] <= 'Z')
        {
            str[i] = str[i] + 32;
        }
    }
}

int get_cpu_count()
{
    int count;
    size_t size = sizeof(count);
    if (sysctlbyname("hw.ncpu", &count, &size, NULL, 0) == 0)
    {
        return count;
    }
    return 1;
}

void get_memory_info()
{
    int mib[2];
    int64_t physical_memory;
    size_t length;

    mib[0] = CTL_HW;
    mib[1] = HW_MEMSIZE;
    length = sizeof(int64_t);
    sysctl(mib, 2, &physical_memory, &length, NULL, 0);
    sys_info.total_mem = physical_memory / 1024; // KB

    mach_msg_type_number_t count = HOST_VM_INFO_COUNT;
    vm_statistics_data_t vmstat;

    if (host_statistics(mach_host_self(), HOST_VM_INFO,
                        (host_info_t)&vmstat, &count) == KERN_SUCCESS)
    {

        unsigned long used = (vmstat.active_count +
                              vmstat.inactive_count +
                              vmstat.wire_count) *
                             getpagesize() / 1024;
        unsigned long free = vmstat.free_count * getpagesize() / 1024;

        sys_info.used_mem = used;
        sys_info.free_mem = free;
    }
}

void get_username(uid_t uid, char *username, size_t size)
{
    struct passwd *pw = getpwuid(uid);
    if (pw)
    {
        strncpy(username, pw->pw_name, size - 1);
        username[size - 1] = '\0';
    }
    else
    {
        snprintf(username, size, "%d", uid);
    }
}

void read_processes()
{
    process_count = 0;

    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
    struct kinfo_proc *proc_list = NULL;
    size_t length = 0;

    if (sysctl(mib, 4, NULL, &length, NULL, 0) < 0)
    {
        return;
    }

    proc_list = malloc(length);
    if (!proc_list)
        return;

    if (sysctl(mib, 4, proc_list, &length, NULL, 0) < 0)
    {
        free(proc_list);
        return;
    }

    int proc_count = length / sizeof(struct kinfo_proc);

    for (int i = 0; i < proc_count && process_count < MAX_PROCESSES; i++)
    {
        struct kinfo_proc *proc = &proc_list[i];

        if (proc->kp_proc.p_stat == 0)
            continue;

        Process *p = &processes[process_count];

        p->pid = proc->kp_proc.p_pid;
        strncpy(p->name, proc->kp_proc.p_comm, sizeof(p->name) - 1);
        p->name[sizeof(p->name) - 1] = '\0';

        get_username(proc->kp_eproc.e_ucred.cr_uid, p->user, sizeof(p->user));

        switch (proc->kp_proc.p_stat)
        {
        case SRUN:
            p->state = 'R';
            break;
        case SSLEEP:
            p->state = 'S';
            break;
        case SSTOP:
            p->state = 'T';
            break;
        case SZOMB:
            p->state = 'Z';
            break;
        default:
            p->state = '?';
            break;
        }

        struct proc_taskinfo ti;
        if (proc_pidinfo(p->pid, PROC_PIDTASKINFO, 0, &ti, sizeof(ti)) > 0)
        {
            p->mem_kb = ti.pti_resident_size / 1024;
        }
        else
        {
            p->mem_kb = 0;
        }
        p->cpu_percent = 0.0;

        process_count++;
    }

    free(proc_list);
}

int compare_cpu(const void *a, const void *b)
{
    Process *pa = (Process *)a;
    Process *pb = (Process *)b;
    if (pb->cpu_percent > pa->cpu_percent)
        return 1;
    if (pb->cpu_percent < pa->cpu_percent)
        return -1;
    return 0;
}

int compare_mem(const void *a, const void *b)
{
    Process *pa = (Process *)a;
    Process *pb = (Process *)b;
    if (pb->mem_kb > pa->mem_kb)
        return 1;
    if (pb->mem_kb < pa->mem_kb)
        return -1;
    return 0;
}

void draw_ui(int sort_mode, int scroll_offset)
{
    clear();

    int row = 0;
    int max_y, max_x;
    getmaxyx(stdscr, max_y, max_x);

    attron(A_BOLD | COLOR_PAIR(1));
    mvprintw(row++, 0, "=== TASK MANAGER ===");
    attroff(A_BOLD | COLOR_PAIR(1));

    mvprintw(row++, 0, "CPUs: %d  |  Memory: %.1f / %.1f GB (%.1f%% used)",
             sys_info.cpu_count,
             sys_info.used_mem / 1024.0 / 1024.0,
             sys_info.total_mem / 1024.0 / 1024.0,
             (double)sys_info.used_mem / sys_info.total_mem * 100);

    mvprintw(row++, 0, "Processes: %d  |  Sort: %s",
             process_count,
             sort_mode == 0 ? "CPU" : "MEM");

    row++;

    attron(A_BOLD);
    mvprintw(row++, 0, "%-8s %-10s %-20s %5s %10s %8s",
             "PID", "USER", "NAME", "STATE", "MEM(KB)", "CPU%");
    attroff(A_BOLD);

    int display_count = max_y - row - 4;
    for (int i = scroll_offset; i < process_count && i < scroll_offset + display_count; i++)
    {
        Process *p = &processes[i];

        if (p->cpu_percent > 50 || p->mem_kb > 500000)
        {
            attron(COLOR_PAIR(2)); // Rot für hohe Auslastung
        }

        mvprintw(row++, 0, "%-8d %-10s %-20s %5c %10lu %7.1f%%",
                 p->pid,
                 p->user,
                 p->name,
                 p->state,
                 p->mem_kb,
                 p->cpu_percent);

        if (p->cpu_percent > 50 || p->mem_kb > 500000)
        {
            attroff(COLOR_PAIR(2));
        }
    }

    if (strlen(status_message) > 0 && (status_sticky || (time(NULL) - status_time < 3)))
    {
        attron(COLOR_PAIR(1));
        mvprintw(max_y - 3, 0, "%s", status_message);
        attroff(COLOR_PAIR(1));
    }

    attron(COLOR_PAIR(1) | A_BOLD);
    mvprintw(max_y - 2, 0, "> %s", command_buffer);
    attroff(COLOR_PAIR(1) | A_BOLD);
    curs_set(0);
    move(max_y - 2, 2 + strlen(command_buffer));

    attron(A_BOLD);
    mvprintw(max_y - 1, 0, "Commands: quit, kill <pid>, search <name>, sort cpu|mem, help  |  [UP/DOWN] Scroll");
    attroff(A_BOLD);

    refresh();
}

void execute_command(char *cmd, int *sort_mode)
{
    if (status_sticky && strlen(cmd) == 0)
    {
        status_message[0] = '\0';
        status_sticky = 0;
        return;
    }

    while (*cmd == ' ')
        cmd++;

    if (strlen(cmd) == 0)
    {
        return;
    }

    char cmd_copy[256];
    strncpy(cmd_copy, cmd, sizeof(cmd_copy) - 1);
    cmd_copy[sizeof(cmd_copy) - 1] = '\0';

    char *arg = strchr(cmd_copy, ' ');
    if (arg)
    {
        *arg = '\0';
        arg++;
        while (*arg == ' ')
            arg++;
    }

    to_lower(cmd_copy);

    if (strcmp(cmd_copy, "help") == 0 || strcmp(cmd_copy, "h") == 0)
    {
        snprintf(status_message, sizeof(status_message),
                 "Commands: quit, kill <pid>, search <name>, sort cpu|mem, refresh, help");
        status_time = time(NULL);
    }
    else if (strcmp(cmd_copy, "quit") == 0 || strcmp(cmd_copy, "q") == 0 || strcmp(cmd_copy, "exit") == 0)
    {
        endwin();
        exit(0);
    }
    else if (strcmp(cmd_copy, "kill") == 0 || strcmp(cmd_copy, "k") == 0)
    {
        if (arg && strlen(arg) > 0)
        {
            pid_t pid = atoi(arg);
            if (pid > 0)
            {
                if (kill(pid, SIGTERM) == 0)
                {
                    snprintf(status_message, sizeof(status_message),
                             "Process %d terminated successfully", pid);
                }
                else
                {
                    snprintf(status_message, sizeof(status_message),
                             "Failed to terminate process %d", pid);
                }
                status_time = time(NULL);
            }
        }
        else
        {
            snprintf(status_message, sizeof(status_message), "Usage: kill <pid>");
            status_time = time(NULL);
        }
    }
    else if (strcmp(cmd_copy, "search") == 0 || strcmp(cmd_copy, "s") == 0)
    {
        if (arg && strlen(arg) > 0)
        {
            char search_lower[256];
            strncpy(search_lower, arg, sizeof(search_lower) - 1);
            to_lower(search_lower);

            int found_count = 0;
            char result[256] = "Found: ";
            int result_len = strlen(result);

            for (int i = 0; i < process_count && found_count < 5; i++)
            {
                char name_lower[256];
                strncpy(name_lower, processes[i].name, sizeof(name_lower) - 1);
                to_lower(name_lower);

                if (strstr(name_lower, search_lower) != NULL)
                {
                    if (found_count > 0)
                    {
                        strncat(result, ", ", sizeof(result) - result_len - 1);
                        result_len += 2;
                    }

                    char temp[64];
                    snprintf(temp, sizeof(temp), "%s(%d)", processes[i].name, processes[i].pid);
                    strncat(result, temp, sizeof(result) - result_len - 1);
                    result_len = strlen(result);
                    found_count++;
                }
            }

            if (found_count > 0)
            {
                if (found_count == 5)
                {
                    strncat(result, "...", sizeof(result) - result_len - 1);
                }
                snprintf(status_message, sizeof(status_message), "%s (press Enter to clear)", result);
                status_time = time(NULL);
                status_sticky = 1;
            }
            else
            {
                snprintf(status_message, sizeof(status_message),
                         "Process '%s' not found", arg);
                status_time = time(NULL);
                status_sticky = 0;
            }
        }
        else
        {
            snprintf(status_message, sizeof(status_message), "Usage: search <name>");
            status_time = time(NULL);
        }
    }
    else if (strcmp(cmd_copy, "sort") == 0)
    {
        if (arg && strlen(arg) > 0)
        {
            char arg_lower[256];
            strncpy(arg_lower, arg, sizeof(arg_lower) - 1);
            to_lower(arg_lower);

            if (strcmp(arg_lower, "cpu") == 0)
            {
                *sort_mode = 0;
                snprintf(status_message, sizeof(status_message), "Sorting by CPU");
                status_time = time(NULL);
            }
            else if (strcmp(arg_lower, "mem") == 0 || strcmp(arg_lower, "memory") == 0)
            {
                *sort_mode = 1;
                snprintf(status_message, sizeof(status_message), "Sorting by Memory");
                status_time = time(NULL);
            }
            else
            {
                snprintf(status_message, sizeof(status_message), "Usage: sort cpu|mem");
                status_time = time(NULL);
            }
        }
        else
        {
            snprintf(status_message, sizeof(status_message), "Usage: sort cpu|mem");
            status_time = time(NULL);
        }
    }
    else if (strcmp(cmd_copy, "refresh") == 0 || strcmp(cmd_copy, "r") == 0)
    {
        snprintf(status_message, sizeof(status_message), "Refreshing process list...");
        status_time = time(NULL);
    }
    else
    {
        snprintf(status_message, sizeof(status_message), "Unknown command: %s (type 'help' for commands)", cmd_copy);
        status_time = time(NULL);
    }
}

int main()
{

    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    nodelay(stdscr, TRUE);
    curs_set(0);

    start_color();
    init_pair(1, COLOR_GREEN, COLOR_BLACK);
    init_pair(2, COLOR_RED, COLOR_BLACK);

    sys_info.cpu_count = get_cpu_count();

    int sort_mode = 0; // 0 = CPU, 1 = Memory
    int scroll_offset = 0;
    time_t last_update = 0;

    while (1)
    {
        time_t now = time(NULL);

        // Aktualisierung alle REFRESH_RATE Sekunden
        if (now - last_update >= REFRESH_RATE)
        {
            get_memory_info();
            read_processes();

            // Sort
            if (sort_mode == 0)
            {
                qsort(processes, process_count, sizeof(Process), compare_cpu);
            }
            else
            {
                qsort(processes, process_count, sizeof(Process), compare_mem);
            }

            last_update = now;
        }

        draw_ui(sort_mode, scroll_offset);

        int ch = getch();
        if (ch != ERR)
        {

            if (ch == '\n' || ch == KEY_ENTER)
            {

                execute_command(command_buffer, &sort_mode);
                command_buffer[0] = '\0';
            }
            else if (ch == KEY_BACKSPACE || ch == 127 || ch == 8)
            {

                int len = strlen(command_buffer);
                if (len > 0)
                {
                    command_buffer[len - 1] = '\0';
                }
            }
            else if (ch == KEY_UP)
            {
                if (scroll_offset > 0)
                    scroll_offset--;
            }
            else if (ch == KEY_DOWN)
            {
                if (scroll_offset < process_count - 10)
                    scroll_offset++;
            }
            else if (ch >= 32 && ch < 127)
            {

                int len = strlen(command_buffer);
                if (len < sizeof(command_buffer) - 1)
                {
                    command_buffer[len] = ch;
                    command_buffer[len + 1] = '\0';
                }
            }
        }

        usleep(100000); // in ms
    }

    endwin();
    return 0;
}
