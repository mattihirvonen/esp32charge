// File: warnings.h
//
// Example to set compiler command line error and warning options from source file !!!
//
// https://gcc.gnu.org/onlinedocs/gcc/Warning-Options.html
//
// #pragma GCC diagnostic push

#ifndef WARNINGS_H
#define WARNINGS_H

#define UNUSED  __attribute__((unused))

//#pragma GCC diagnostic error   "-Wall"    // Treat all -Wall warnings as errors
#pragma   GCC diagnostic warning "-Wall"    // Enable -Wall   warnings
#pragma   GCC diagnostic warning "-Wextra"  // Enable -Wextra warnings

#pragma GCC diagnostic warning "-Wmisleading-indentation"  // Old source is full of these !

#endif // WARNINGS_H
