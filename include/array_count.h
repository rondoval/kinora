/* SPDX-License-Identifier: MPL-2.0 */
/*
 * array_count.h - how many elements an array has.
 */
#ifndef KINORA_ARRAY_COUNT_H
#define KINORA_ARRAY_COUNT_H

#define ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0])) /* of an array itself, not of a pointer to its first element */

#endif /* KINORA_ARRAY_COUNT_H */
