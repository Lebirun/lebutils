#include <errno.h>
#include <getopt.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <ctype.h>
#include "cu.h"

struct tz_entry {
    const char *name;
    int offset_hours;
    int offset_minutes;
};

static const struct tz_entry timezones[] = {
    {"UTC", 0, 0},
    {"GMT", 0, 0},
    {"WET", 0, 0},
    {"GMT0", 0, 0},
    {"GMT+0", 0, 0},
    {"GMT-0", 0, 0},
    {"CET", 1, 0},
    {"MET", 1, 0},
    {"Europe/Berlin", 1, 0},
    {"Europe/Paris", 1, 0},
    {"Europe/London", 0, 0},
    {"Europe/Rome", 1, 0},
    {"Europe/Madrid", 1, 0},
    {"Europe/Amsterdam", 1, 0},
    {"Europe/Vienna", 1, 0},
    {"Europe/Brussels", 1, 0},
    {"Europe/Prague", 1, 0},
    {"Europe/Budapest", 1, 0},
    {"Europe/Warsaw", 1, 0},
    {"Europe/Athens", 2, 0},
    {"Europe/Helsinki", 2, 0},
    {"Europe/Istanbul", 3, 0},
    {"Europe/Moscow", 3, 0},
    {"Europe/Dubai", 4, 0},
    {"Europe/Bangkok", 7, 0},
    {"Europe/Hong_Kong", 8, 0},
    {"Europe/Tokyo", 9, 0},
    {"Europe/Sydney", 10, 0},
    {"EST", -5, 0},
    {"CST", -6, 0},
    {"MST", -7, 0},
    {"PST", -8, 0},
    {"EST5EDT", -5, 0},
    {"CST6CDT", -6, 0},
    {"MST7MDT", -7, 0},
    {"PST8PDT", -8, 0},
    {"America/New_York", -5, 0},
    {"America/Chicago", -6, 0},
    {"America/Denver", -7, 0},
    {"America/Los_Angeles", -8, 0},
    {"America/Anchorage", -9, 0},
    {"America/Toronto", -5, 0},
    {"America/Mexico_City", -6, 0},
    {"America/argentina/Buenos_Aires", -3, 0},
    {"America/Sao_Paulo", -3, 0},
    {"Africa/Cairo", 2, 0},
    {"Africa/Lagos", 1, 0},
    {"Africa/Johannesburg", 2, 0},
    {"Asia/Shanghai", 8, 0},
    {"Asia/Tokyo", 9, 0},
    {"Asia/Seoul", 9, 0},
    {"Asia/Bangkok", 7, 0},
    {"Asia/Singapore", 8, 0},
    {"Asia/Hong_Kong", 8, 0},
    {"Asia/Mumbai", 5, 30},
    {"Asia/Kolkata", 5, 30},
    {"Asia/Jakarta", 7, 0},
    {"Australia/Sydney", 10, 0},
    {"Australia/Melbourne", 10, 0},
    {"Australia/Brisbane", 10, 0},
    {"Pacific/Auckland", 12, 0},
    {NULL, 0, 0}
};

static int parse_gmt_offset(const char *tz_str, int *hours, int *minutes) {
    const char *p;
    int sign;
    int h, m;

    if (tz_str[0] != 'G' || tz_str[1] != 'M' || tz_str[2] != 'T') {
        return 0;
    }

    p = tz_str + 3;
    if (*p == '\0') {
        *hours = 0;
        *minutes = 0;
        return 1;
    }

    if (*p == '+') {
        sign = 1;
        p++;
    } else if (*p == '-') {
        sign = -1;
        p++;
    } else {
        return 0;
    }

    if (!isdigit((unsigned char)*p)) return 0;
    h = 0;
    while (*p >= '0' && *p <= '9') {
        if (h > 14) return 0;
        h = h * 10 + (*p - '0');
        p++;
    }

    m = 0;
    if (*p == ':') {
        p++;
        if (!isdigit((unsigned char)*p)) return 0;
        while (*p >= '0' && *p <= '9') {
            if (m > 59) return 0;
            m = m * 10 + (*p - '0');
            p++;
        }
    }

    if (*p != '\0' || h > 14 || m > 59) {
        return 0;
    }

    *hours = sign * h;
    *minutes = sign * m;
    return 1;
}

static const struct tz_entry *lookup_timezone(const char *tz_str) {
    int i;

    for (i = 0; timezones[i].name; i++) {
        if (strcasecmp(timezones[i].name, tz_str) == 0) {
            return &timezones[i];
        }
    }
    return NULL;
}

static int get_timezone_offset(const char *tz_str, int *hours, int *minutes) {
    int h, m;
    const struct tz_entry *tz;

    h = 0;
    m = 0;

    if (parse_gmt_offset(tz_str, &h, &m)) {
        *hours = h;
        *minutes = m;
        return 1;
    }

    tz = lookup_timezone(tz_str);
    if (tz) {
        *hours = tz->offset_hours;
        *minutes = tz->offset_minutes;
        return 1;
    }

    return 0;
}

int cmd_date(int argc, char **argv) {
    static const struct option options[] = {
        {"utc", no_argument, NULL, 'u'},
        {"timezone", required_argument, NULL, 't'},
        {"reference", required_argument, NULL, 'r'},
        {"date", required_argument, NULL, 'd'},
        {"iso-8601", no_argument, NULL, 'I'},
        {"rfc-email", no_argument, NULL, 'R'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    const char *zone, *format;
    char *end, *buf, *local_format, *p;
    struct stat st;
    struct tm *tm;
    time_t now, adjusted;
    int opt, hours, minutes, offset = 0;
    size_t size;

    now = time(NULL);
    zone = format = NULL;
    while ((opt = getopt_long(argc, argv, "ut:r:d:IRh", options, NULL)) != -1) {
        if (opt == 'u') zone = "UTC";
        else if (opt == 't') zone = optarg;
        else if (opt == 'I') format = "%Y-%m-%d";
        else if (opt == 'R') format = "%a, %d %b %Y %H:%M:%S %z";
        else if (opt == 'r') {
            if (stat(optarg, &st)) {
                perror(optarg);
                return 1;
            }
            now = st.st_mtime;
        } else if (opt == 'd') {
            errno = 0;
            if (*optarg != '@') goto invalid;
            now = strtoll(optarg + 1, &end, 10);
            if (end == optarg + 1 || *end || errno) goto invalid;
        } else if (opt == 'h') {
            puts("Usage: date [OPTIONS] [+FORMAT]\n"
                 "Print the current date and time or format a supplied time.\n"
                 "\n"
                 "  -u, --utc             Display time in UTC\n"
                 "  -t, --timezone ZONE   Use a zone such as CET or GMT+05:30\n"
                 "  -r, --reference FILE  Use the modification time of FILE\n"
                 "  -d, --date @SECONDS   Use seconds since the Unix epoch\n"
                 "  -I, --iso-8601        Print the date as YYYY-MM-DD\n"
                 "  -R, --rfc-email       Print an email date with a numeric time zone\n"
                 "  -h, --help            Show this help\n"
                 "\n"
                 "Use +FORMAT in place of -I or -R. Quote formats containing spaces.\n"
                 "  %Y  Four-digit year     %H  Hour (00-23)     %z  UTC offset\n"
                 "  %m  Month (01-12)       %M  Minute           %a  Short weekday\n"
                 "  %d  Day of month        %S  Second           %%  Literal %\n"
                 "\n"
                 "Examples\n"
                 "  date -t GMT+05:30 '+%H:%M %z'\n"
                 "  date -u -d @0 '+%Y-%m-%d %H:%M:%S'");
            return 0;
        } else return 1;
    }
    if (optind < argc) {
        if (format || argc != optind + 1 || *argv[optind] != '+') goto invalid;
        format = argv[optind] + 1;
    }
    if (zone) {
        if (!get_timezone_offset(zone, &hours, &minutes)) goto invalid;
        offset = hours * 3600 + minutes * 60;
        if (__builtin_add_overflow(now, (time_t)offset, &adjusted)) goto invalid;
        tm = gmtime(&adjusted);
        if (tm) tm->tm_gmtoff = offset;
    } else tm = localtime(&now);
    if (!tm) goto invalid;
    if (!format) format = zone ? "%a %b %d %H:%M:%S %z %Y" : "%a %b %d %H:%M:%S %Z %Y";
    if (strlen(format) > (SIZE_MAX - 1) / 64) return 1;
    size = strlen(format) * 64 + 1;
    buf = malloc(size);
    if (!buf) return 1;
    local_format = NULL;
    if (zone && offset && strstr(format, "%Z")) {
        local_format = strdup(format);
        if (!local_format) {
            free(buf);
            return 1;
        }
        for (p = local_format; *p; p++) {
            if (*p != '%' || !p[1]) continue;
            if (*++p == 'Z') *p = 'z';
        }
        format = local_format;
    }
    if (*format && !strftime(buf, size, format, tm)) {
        free(local_format);
        free(buf);
        goto invalid;
    }
    puts(*format ? buf : "");
    free(local_format);
    free(buf);
    return 0;

invalid:
    fprintf(stderr, "date: invalid time, timezone or format\n");
    return 1;
}
