/* SPDX-License-Identifier: MPL-2.0 */
/*
 * time_units.h - how many of one unit of time make another.
 *
 * A film's times (VCTime, libraries/videocodec.h) are in microseconds throughout; what people and
 * ARexx scripts give and get is in seconds or milliseconds.
 */
#ifndef KINORA_TIME_UNITS_H
#define KINORA_TIME_UNITS_H

#define MICROSECONDS_PER_MILLISECOND 1000
#define MICROSECONDS_PER_SECOND 1000000
#define MILLISECONDS_PER_SECOND 1000
#define SECONDS_PER_MINUTE 60
#define MINUTES_PER_HOUR 60

#endif /* KINORA_TIME_UNITS_H */
