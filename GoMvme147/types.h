//
//  types.h
//
//  Created by Olivier De Smet on 12/01/2017.
//  Copyright © 2017 Olivier De Smet. All rights reserved.
//

#ifndef TYPES_H
#define TYPES_H

#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct CPU30 CPU30;                 // s93: one emulated CPU (system.h)

typedef uint64_t QWORD;
typedef int64_t SQWORD;
typedef int32_t SDWORD;
typedef uint32_t DWORD;
typedef int16_t SWORD;
typedef uint16_t WORD;
typedef int8_t SBYTE;
typedef uint8_t BYTE;

#define MAX_PATH 1024

#endif /* system_h */
