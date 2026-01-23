
#if 0  //=======================================================================

Voltage meters are also used to indicate battery state of charge. Digital voltmeters provide
the accuracy to read the voltage in hundredths and are relatively inexpensive and easy to
use. The main problem with relying on voltage reading is the high degree of battery voltage
variation through out the day. Battery voltage reacts highly to charging and discharging. As a
battery is charged the indicated voltage increases and, as discharging occurs, the indicated
voltage decreases. With experience, one can accurately determine state of charge using a
voltmeter.

Percentage  12 Volt           Specific 
of Charge   Battery           Gravity
            Voltage
--------------------------------------
   100      12.70             1.265
   95       12.64             1.257
   90       12.58             1.249
   85       12.52             1.241
   80       12.46             1.233
   75       12.40             1.225
   70       12.36             1.218
   65       12.32             1.211
   60       12.28             1.204
   55       12.24             1.197
   50       12.20             1.190  (some tables claims 60% at 12.20V)
   45       12.16             1.183
   40       12.12             1.176
   35       12.08             1.169
   30       12.04             1.162
   25       12.00             1.155
   20       11.98             1.148
   15       11.96             1.141
   10       11.94             1.134
   5        11.92             1.127
Discharged  11.90             1.120

INA219 :
* Resolution 10 uV / bit (full scale range +-40 mV)
* Full scale ranges 40 mV ... 320 mV (depend on gain setting)
* +-4000 (+-12 bits)

INA226:
* Resolution 2.5 uV / bit
* Full scale range 80 mV
* +-32000 (+-15 bits)

Rmeasure external shunt:
* 75mV / 100A (750 uOhm)
* INA219 fs  53.3 A (40 mV range) -> 13.0 mA/bit
* INA226 fs 106.7 A (80 mV range) ->  3.3 mA/bit

Rmeasure INA module:
* 0.1 ohm (100000 uOhm)

#endif //=======================================================================

#include <stdint.h>
#include "Arduino.h"
#include <Wire.h>

//#include <task.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"

#include "warnings.h"
#include "INA219.h"
#include "measure.h"

#define  CAPASITY_Ah     90     // Default battery capacity
#define  HISTORY_PERIOD  10     // Default data set sample rate [s]

void  dmesg (char *message1);
void *psramMemory( int memsize );

#if USE_PSRAM == 0
history_t  history_static;
#endif
history_t *history;

// Strategy:
// - Raise measure task's priority over other task's priority to
//   offer better measurement sample timing
// - With dual core processor dedicate measurement task to core where
//   is less other tasks to to offer better measurement sample timing
// - 32 bit integer arithmetics is enough to calculate charge.
//   Use unit [mA*s] where 0x7fffffff equals 596.5 [Ah]
// - Configure INA219 to make continuous hardware avraging of 16 A/D
//   samples which takes 8.5 ms time

#if       CONFIG_IDF_TARGET_ESP32S3
#define   TASK_MEASURE_CORE    1        // loop() run on core 1, other task's default core is 0
#endif
#define   tskMEASURE_PRIORITY  2        // Normal priority for task's and loop() is 1
#define   MEASURE_STACK_SIZE   2048     // Bytes not words!  configMINIMAL_STACK_SIZE is 828

// Public object(s)
INA219  INA( INA219_ADDRESS );

// Local variables, which accessed with multiple CPU cores
// (how to make sure latest valid data is in inter CPU common memory and
// do not reside only in one one CPU core's cache memory ???)
// Read also https://gcc.gnu.org/onlinedocs/gcc/_005f_005fatomic-Builtins.html

// NOTE(s):
// - All MEASURE instances should use this same data!
// - There is started only one measure task
// 
static volatile int started = 0;        // allow to start only one measurement task
static volatile int timingDelay[22];    // task's measured timing statistics 
                                        //
static volatile int _uV;                // "raw" shunt voltage measurement result in micro volts
static volatile int _mV;                // "raw" bus   voltage measurement result in milli volts
static volatile int _mA;                // "raw" bus   current measurement result in milli amperes
static volatile int _mAs = 0;           // cumulative charge in milli ampere seconds
static volatile int _mA1s;              // average current measurement over 1 second period
static volatile int _efficiency =  95;  // battery charging efficiency [%]
static volatile int _offset     = -10;  // input offset error [uV]

static volatile int _capacity_mAs = 1000 * 3600 * CAPASITY_Ah;

#if 1
// Real boat
static volatile int _Rshunt = 750;      // micro ohm - 75 mV / 100 A
static volatile int _scaleI = 138;      // current scaling normalize to 100 %
static volatile int _scaleU = 1000;     // voltage scaling normalize to 100.0 %
static volatile int _compU  = 0;        // bus voltage sense wire loss compensation  [mV/A]
#else
// Home test
static volatile int _Rshunt = 100000;   // micro ohm
static volatile int _scaleI = 612;      // current scaling normalize to 100%
static volatile int _compU  = 50;       // bus voltage sense wire loss compensation  [mV/A]
#endif

int  charge_percent( int mAs, int capacity_Ah );
void collect_task_schedule_delay_statistics( int msDelay );
void update_measurement_history( int mV, int mA1s, int mAs );


// Trick: Set "scale" multiplier to 612 (== 6.12x)
// Notify wiring resistances in my measurement test circuit
// There is
// - 0.100 ohm external current shunt resistor parallel with
// - (0.32 + 0.1) ohm measurement circuit where
// - 0.32 ohm is wiring resistance (4m wire 0.22 mm2) series with
// - 0.1  ohm current shunt resistor in Adafruit INA219 module
// --> scale = 612
//
// https://www.freertos.org/a00125.html
//
void vTaskMeasure( void * pvParameters )
{
    #define DBGPIN  2  // GPIO

    static char s[64];  // Do not use stack space

    // Note: Select SAMPLES_PER_SECOND between range 10 ... 100
    // ( 10, 20, 25, 40, 50, 100 )

    #define SAMPLES_PER_SECOND   100
    #define SAMPLE_PERIOD       (1000 / SAMPLES_PER_SECOND)    // [ms]

    int ledstate = 0;
    int dbgpin   = 0;

    TickType_t        xLastWakeTime;
    const TickType_t  xFrequency = SAMPLE_PERIOD;   // in tick(s) [ms]
    BaseType_t UNUSED xWasDelayed;

    Serial.print(  "Measure started on: Core ");
    Serial.println( xPortGetCoreID() );
    Serial.print(  "Measure task stack size: " );
    Serial.println( MEASURE_STACK_SIZE );
    Serial.print(  "Measure task priority:   ");
    Serial.println( uxTaskPriorityGet(NULL) );
    Serial.println();

    snprintf(s, sizeof(s), "[%s] is running on core %i (priority %i)",
                __func__, xPortGetCoreID(), uxTaskPriorityGet(NULL) );
    dmesg(s);
    
    // initialize digital pin LED_BUILTIN as an output.
    // pinMode(LED_BUILTIN, OUTPUT);
       pinMode(DBGPIN, OUTPUT);

    INA.reset();   // Set INA chip mode continuous 16 samples averaging

    // Initialise the xLastWakeTime variable with the current time.
    xLastWakeTime = xTaskGetTickCount ();
    memset( (void*)timingDelay, 0, sizeof(timingDelay) );

    // Select measurement history data memory
    #if USE_PSRAM
    history = (history_t *) psramMemory( sizeof(history_t) );
    Serial.println();
    #else
    history = &history_static;
    #endif

    // Initialize measurement data and history at startup
    _mAs = 0;
    memset(history, 0, sizeof(history_t));
    history->period = HISTORY_PERIOD;
    
    while ( 1 )
    {
        int sum_uV   = 0;    // Shunt
        int sum_mV   = 0;    // Bus
        int sum_mA1s = 0;
        int sum_mAs  = 0;
        int samples  = 0;
        int mA_charge;

        // For loop takes one second:  SAMPLES_PER_SECOND * xFrequency

        for ( int i = 0; i < SAMPLES_PER_SECOND; i++ )
        {
            TickType_t  scheduleTime = xLastWakeTime + xFrequency;

            // Wait for the next cycle.
            xWasDelayed = xTaskDelayUntil( &xLastWakeTime, xFrequency );
            digitalWrite(DBGPIN, (dbgpin++ & 1));

            int msDelay = xTaskGetTickCount() - scheduleTime;

            collect_task_schedule_delay_statistics( msDelay );

            // Perform action here. xWasDelayed value can be used to determine
            // whether a deadline was missed if the code here took too long.
            // NOTE:
            // - neg.input: battery terminal (bus voltage to ground measurement terminal)
            // - pos.input: load    terminal

            int uV =  INA.shunt_uV() - _offset;
            int mV =  INA.bus_mV();
            int mA = (1000 * uV) / _Rshunt;
 
            mA  = (mA * _scaleI ) / 100;
            mV  = (mV * _scaleU ) / 1000;
            mV -= (mA * _compU  ) / 1000;

            // Discharging
            if ( mA <= 0 ) {
                 mA_charge = mA;
            }
            // Charging
            else {
                 mA_charge = (mA * _efficiency) / 100;

                // Long term integrate charge state back to zero if use battery charger
                // NOTE: This will not work with small solar panel chargers !!!
                #define SMALL_CURRENT_mA   150
                #define CHARGE_05Ah       (500*3600)   // 0.5 Ah

                if ( mA_charge < SMALL_CURRENT_mA ) {
                    if ( abs(_mAs) < CHARGE_05Ah  ) {
                        mA_charge = (_mAs > 0) ? -mA_charge : mA_charge;
                    }
                 }
            }

            if ( msDelay >= 0 )          // Some cases at start msDelay might be negative ?!!
            {
                samples  += 1;
                sum_uV   += uV;          // I sense voltage
                sum_mV   += mV;          // Bus voltage
                sum_mA1s += mA;          // Raw charging current (measure with slow DMM)
                sum_mAs  += mA_charge;   // Charging with efficiency                
                _mA       = mA;          // Update "raw" current  measuremeunt result
            }
        }

        // Update one time per second
        if ( samples )
        {
            _uV       = sum_uV   / samples;
            _mV       = sum_mV   / samples;
            _mA1s     = sum_mA1s / samples;
            mA_charge = sum_mAs  / samples;  // Efective charge/discharge current

            if ( _mAs < _capacity_mAs ) {
                 _mAs += mA_charge;
            }
            update_measurement_history( _mV, _mA1s, _mAs );
        }
        if ( ledstate ) {  digitalWrite(LED_BUILTIN, LOW);  ledstate = 0; }  // turn the LED off by making the voltage LOW
        else            {  digitalWrite(LED_BUILTIN, HIGH); ledstate = 1; }  // turn the LED on (HIGH is the voltage level)
    }
}


int charge_percent( int mAs, int capacity_Ah )
{
    int capacity_As = capacity_Ah * 3600;

    return (mAs / capacity_As) / 10;
}


void collect_task_schedule_delay_statistics( int msDelay )
{
    // Collect "histogram" how task delayed from shedule time
    // - indexes  0..9  contain count of delays 0 to 9  ms
    // - indexes 10..19 contain count of delays 0 to 99 ms (10 ms steps)
    // - index   20     contain count of delays more than 99ms
    // - index   21     contain count of too early shedule
    if ( msDelay < 0 ) {
        timingDelay[ 21 ] += 1;
//              continue;
    }
    if ( msDelay >= 100 ) {
        timingDelay[ 20 ] += 1;
    }
    else if ( msDelay >= 10 ) {
        timingDelay[ 10 + (msDelay / 10) ] += 1;
    }
    else {
        timingDelay[ msDelay ] += 1;
        timingDelay[ 10   ]    += 1;
    }
}


// Function called once per second
void update_measurement_history( int mV, int mA, int mAs )
{
    static unsigned int counter;
    static          int sum_mA;

    volatile dataset_t  *pd;
    unsigned int         ix = history->wrix;

    sum_mA += mA;
    if ( ++counter < history->period ) {
        return;
    }
    counter = 0;

    if ( ++ix >= HISTORY_SIZE ) {
           ix  = 0;
    }
    pd      = &history->data[ix];
    #if 1
    mA      = sum_mA / (signed) history->period;  // Average current over period
    #endif
    pd->mAs = mAs;
    pd->mA  = mA; 
    pd->mV  = mV;
    sum_mA  = 0;
    history->wrix = ix; // Update wrix to point latest "ready" dataset_t

    #if 0
    static char s[88];
    snprintf(s, sizeof(s), "%s: ix=%d mAs=%d mA=%d mV=%d sum_mA=%d period=%d mA=%d", "&",
                            ix, pd->mAs, pd->mA, pd->mV, sum_mA, history->period, mA);
    dmesg(s);
    #endif
}

////////////////////////////////////////////////////////
//
//  Constructor
//
/*!
 *  @brief  Instantiates a new MEASURE class
 *  @param  none
 */
MEASURE::MEASURE()
{
}


/*!
 *  @brief MEASURE class destructor
 */
MEASURE::~MEASURE()
{
}


// Arduino style module initialization
void MEASURE::begin( int scale_100 )
{
    if (scale_100 ) {
        _scaleI = scale_100;
    }

    if ( started ) {    // Run only one measurement task 
         return;
    }
    started = 1;

    Wire.begin();
    if ( INA.begin() )  { Serial.println("I2C connect to INA ok");     }
    else                { Serial.println("could not I2C connect to INA. Fix and Reboot"); }
    Serial.println();

    #ifdef TASK_MEASURE_CORE
    BaseType_t UNUSED measure_taskCreated = xTaskCreatePinnedToCore (vTaskMeasure, "Measure", MEASURE_STACK_SIZE, NULL, tskMEASURE_PRIORITY, NULL, TASK_MEASURE_CORE);
    #else
    BaseType_t UNUSED measure_taskCreated = xTaskCreate (vTaskMeasure, "Measure", MEASURE_STACK_SIZE, NULL, tskMEASURE_PRIORITY, NULL);
    #endif
}


// Latest "raw" shunt voltage mearurement result [uV]
int MEASURE::uV( void )
{   return _uV;  }


// Latest "raw" bus voltage mearurement result [mV]
int MEASURE::mV( void )
{   return _mV;  }


// Latest "raw" current measurement result [mA]
int MEASURE::mA( void )
{   return _mA;  }


// Cumulative charge sum [mA*s]
int MEASURE::mAs( void )
{   return _mAs;  }


// Current measurement average over 1 second period [mA]
// Average of SAMPLES_PER_SECOND
int MEASURE::mA1s( void )
{   return _mA1s;  }


// Get R shunt resistence[ u ohm]
int MEASURE::Rshunt( void )
{
    return _Rshunt;
}


// Get differential amplifier offset error [uV]
int MEASURE::offset( void )
{
    return _offset;
}


// Get charging operating efficiency [%]
int MEASURE::efficiency( void )
{
    return _efficiency;
}


// Get current measurement calibration scale [%]
int MEASURE::scaleI( void )
{
    return _scaleI;
}


// Get bus voltage measurement calibration scale [%]
int MEASURE::scaleU( void )
{
    return _scaleU;
}


// Get bus voltage measurement correction [mV/A]
int MEASURE::compU( void )
{
    return _compU;
}


// Set R shunt resistence[ u ohm]
int MEASURE::setRshunt( int micro_ohm )
{
    _Rshunt = micro_ohm;
    return _Rshunt;
}


// Set diff apmlifier offset error [uV]
int MEASURE::setOffset( int uV )
{
    _offset = uV;
    return _offset;
}


int MEASURE::setIscale( int scale_100 )
{
    _scaleI = scale_100;
    return _scaleI;
}


int MEASURE::setUscale( int scale_100 )
{
    _scaleU = scale_100;
    return _scaleU;
}


int MEASURE::setUcomp( int mVA )
{
    _compU = mVA;
    return _compU;
}

// Set battery charge state
// Use for reset/init cumulative sum calculation
int MEASURE::setAh( int Ah )
{
    _mAs = 1000 * (3600 * Ah);
    return Ah;
}


// Set charging operating efficiency [%]
int MEASURE::setEfficiency( int percent )
{
    _efficiency = percent;
    return _efficiency;
}


// Get schedule statistics
int MEASURE::getStat( int select )
{
    select = abs( select );
    if ( select > (sizeof(timingDelay) / sizeof(int)) ) return -1;  // ERROR

    return timingDelay[ select ]; 
}


// Get measurement history data
int MEASURE::getHistoryData( dataset_t *data, unsigned int index )
{
    static int wrix;              // Saved current wrix

    if ( !data ) {                // Save reference "data pointer" for later calls
        wrix = history->wrix;     // "wrix" might change between sub sequent calls
        return 0;                 // to this function (by MEASURE task)
    }
    // Check "index" argument validity -- ToDo: fix compiler warning
    if ( !(-HISTORY_SIZE < index) && (index < HISTORY_SIZE) ) {
         memset( data, 0, sizeof(dataset_t) );
         #if  0
         char s[64];
         snprintf(s, sizeof(s), "%s: wrix=%d index=%d", __func__, wrix, index);
         dmesg(s);
         #endif
         return 0;
    }
    index += wrix;
    if ( index < 0 ) {              // Typically we want to read from current to past !
         index += HISTORY_SIZE;
    }
    if ( index >= HISTORY_SIZE ) {  // Force normalization to valid range
         index %= HISTORY_SIZE;
    }
    memcpy( data, &history->data[index], sizeof(dataset_t) );

    #if  0
    char s[64];
    snprintf(s, sizeof(s), "%s: wrix=%d index=%d mAs=%d mA=%d, mV=%d", __func__, wrix, index, data->mAs, data->mA, data->mV);
    dmesg(s);
    #endif

    return 1; 
}


// Get measurement history period [s]
int MEASURE::getHistoryPeriod( void )
{
    return  history->period;
}


// Set measurement history period [s]
int MEASURE::setHistoryPeriod( unsigned int period_s )
{
    history->period = period_s;
    return   period_s;
}
