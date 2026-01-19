#ifndef _LIB_MEASURE_
#define _LIB_MEASURE_

#include <stdint.h>     // uint16_t
#include "Arduino.h"
#include "Wire.h"

#if       CONFIG_IDF_TARGET_ESP32S3   // ESP32S3 (Seeed Studio XIAO)
#define   USE_PSRAM     1
#define   HISTORY_SIZE  100000        // Count of data entries (ring buffer)

#elif     CONFIG_IDF_TARGET_ESP32     // NodeMCU-ESP32 (jOY-iT)
#define   USE_PSRAM     0
#define   HISTORY_SIZE  7000          // Count of data entries (ring buffer)
#define   LED_BUILTIN   2

#else
#error    "Unknown ESP32"
#endif

// History example:
// - 10000 data samples * 8 bytes/sample => buffer size 80 kB
// - 10000 data samples * 10 sec. sample period => 27.7h measurement history
// Probably 16000 is max samples without PSRAM, because measure.flush() method
// feel not to operate and flush write(s) to LittleFS flash memory.

typedef struct          // Size 8 bytes
{
    int32_t    mAs;     // Charge state
    int16_t    mA;      // Charge current
    int16_t    mV;      // Ubus
}dataset_t;

typedef struct
{
    unsigned int  period;  // Sample period [s]
    unsigned int  wrix;    // Index of last write;
    //
    dataset_t  data[HISTORY_SIZE];
} history_t;


class MEASURE
{
    public:
        explicit MEASURE();
        ~MEASURE();

        void  begin( int scale_100 );

        int   uV();    // Shunt
        int   mV();    // Bus
        int   mA();
        int   mAs();
        int   mA1s();
        int   Rshunt();
        int   offset();
        int   efficiency();
        int   scaleI();
        int   scaleU();
        int   compU();

        int   setUcomp(  int mVA );
        int   setRshunt( int micro_ohm );
        int   setOffset( int uV );
        int   setIscale( int scale_100 );
        int   setUscale( int scale_100 );
        int   setAh( int Ah );
        int   setEfficiency( int percent );

        int   getStat( int select );
        int   getHistoryData( dataset_t *data, unsigned int index );
        int   setHistoryPeriod( unsigned int period_s );
        int   getHistoryPeriod( void );


    private:
/*
        volatile int _mA;                // "raw" current measurement result in milli amperes
        volatile int _mAs = 0;           // Cumulative charge in milli ampere seconds
        volatile int _mA1s;              // Average current measurement over 1 second period
        volatile int _Rshunt = 100000;   // micro ohm
        volatile int _scale  = 100;      // normalize to 100
        volatile int _efficiency = 80;   // battery charging efficiency [%]
*/
};

#endif // _LIB_MEASURE_
