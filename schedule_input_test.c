#define main admin_application_main
#include "../admin.c"
#undef main

#include <assert.h>

int main(void)
{
    int64_t morning, evening, midnight, noon;
    const char *error = NULL;
    int64_t now = (int64_t)time(NULL);

    assert(parse_local_datetime("2027-01-15", "10:00 AM", &morning));
    assert(parse_local_datetime("2027-01-15", "10:00 am", &morning));
    assert(parse_local_datetime("2027-01-15", "10:00 PM", &evening));
    assert(parse_local_datetime("2027-01-15", "10:00 pm", &evening));
    assert(parse_local_datetime("2027-01-15", "12:00 AM", &midnight));
    assert(parse_local_datetime("2027-01-15", "12:00 PM", &noon));
    assert(evening - morning == 12 * 60 * 60);
    assert(noon - midnight == 12 * 60 * 60);

    /* Invalid calendar dates and malformed date/time formats. */
    assert(!parse_local_datetime("2027-02-31", "10:00 AM", &morning));
    assert(!parse_local_datetime("2027-02-29", "10:00 AM", &morning));
    assert(parse_local_datetime("2028-02-29", "10:00 AM", &morning));
    assert(!parse_local_datetime("2027/01/15", "10:00 AM", &morning));
    assert(!parse_local_datetime("2027-1-15", "10:00 AM", &morning));
    assert(!parse_local_datetime("2027-01-15", "11-34 AM", &morning));
    assert(!parse_local_datetime("2027-01-15", "11:34", &morning));
    assert(!parse_local_datetime("2027-01-15", "1:34 AM", &morning));
    assert(!parse_local_datetime("2027-01-15", "11:4 AM", &morning));
    assert(!parse_local_datetime("2027-01-15", "00:30 AM", &morning));
    assert(!parse_local_datetime("2027-01-15", "13:00 PM", &morning));
    assert(!parse_local_datetime("2027-01-15", "10:60 AM", &morning));
    assert(!parse_local_datetime("2027-01-15", "10:00 XX", &morning));
    assert(!parse_local_datetime("2027-01-15", "10:00 AM extra", &morning));

    /* A calendar day before today must be rejected as a past schedule. */
    {
        time_t current_time = time(NULL);
        struct tm previous_day;
        assert(localtime_r(&current_time, &previous_day) != NULL);
        previous_day.tm_mday -= 1;
        previous_day.tm_hour = 12;
        previous_day.tm_min = 0;
        previous_day.tm_sec = 0;
        previous_day.tm_isdst = -1;
        {
            time_t previous_timestamp = mktime(&previous_day);
            assert(previous_timestamp != (time_t)-1);
            assert(!validate_schedule_values((int64_t)previous_timestamp,
                                             (int64_t)previous_timestamp + 3600,
                                             5, now, &error));
            assert(error != NULL);
            error = NULL;
        }
    }

    /* Schedule rules: past start, invalid ordering, duration and grace. */
    assert(!validate_schedule_values(now - 60, now + 60, 5, now, &error));
    assert(error != NULL);
    error = NULL;
    assert(!validate_schedule_values(now + 120, now + 60, 5, now, &error));
    assert(error != NULL);
    error = NULL;
    assert(!validate_schedule_values(now + 60, now + 86461, 5, now, &error));
    assert(error != NULL);
    error = NULL;
    assert(!validate_schedule_values(now + 60, now + 120, 0, now, &error));
    assert(error != NULL);
    error = NULL;
    assert(!validate_schedule_values(now + 60, now + 120, 61, now, &error));
    assert(error != NULL);
    error = NULL;
    assert(validate_schedule_values(now + 60, now + 120, 5, now, &error));

    puts("PASS: strict date/time formats, impossible dates, leap years, past dates, ordering, duration and grace boundaries");
    return 0;
}
