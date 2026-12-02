/*
 * This file is part of Espruino, a JavaScript interpreter for Microcontrollers
 *
 * Copyright (C) 2013 Gordon Williams <gw@pur3.co.uk>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * ----------------------------------------------------------------------------
 * This file is designed to be parsed during the build process
 *
 * Contains built-in functions for Maths
 * ----------------------------------------------------------------------------
 */
#include "jswrap_math.h"
#include "jsvariterator.h"

static bool isNegativeZero(double x) {
  double NEGATIVE_ZERO = -0.0;
  long long *NEGATIVE_ZERO_BITS = (long long*)&NEGATIVE_ZERO;
  long long *DOUBLE_BITS = (long long*)&x;
  return *DOUBLE_BITS == *NEGATIVE_ZERO_BITS;
}

#ifdef SAVE_ON_FLASH_EXTREME
// Replace `dsub` with a negate + add
// GCC requires '-ffreestanding' option for this to work
/*
00039540 g     F .text	000006ec .hidden __aeabi_dadd
0003a938 g     F .text	00000730 .hidden __aeabi_dsub
*/
double __aeabi_dsub(double a, double b) {
  // flip top bit of 64 bit number (the sign bit)
  ((uint32_t*)&b)[1] ^= 0x80000000; // assume little endian
  return a + b;
}
#endif

double jswrap_math_sin(double x) {
#ifdef SAVE_ON_FLASH_MATH
  /* To save on flash, do our own sin function that's slower/nastier
   * but is smaller! If we pull in gcc's it adds:
   * __kernel_rem_pio2    2054 bytes
   * __ieee754_rem_pio2   1060 bytes
   * __kernel_cos         584 bytes
   * __kernel_sin         364 bytes
   *
   * So about 3k, just for sin.
   * */
  // exploit symmetry - we're only accurate when x is small
  if (x<0) x=PI-x;
  int xi = (int)(x/PI);
  x -= xi*PI;
  if (x>PI/2) x=PI-x;
  // Taylor series expansion of 'sin'
  double r = x; // running total
  double x2 = x*x; // precalculate x^2
  double xpow = x; // running power
  unsigned int factorial = 1; // running factorial
  unsigned int i;
  for (i=1;i<10;i++) {
    xpow = xpow*x2;
    factorial *= (i*2)*((i*2)+1);
    double term = xpow / factorial;
    if (i&1) r-=term; else r+=term;
  }
  // symmetry
  if (xi&1) r=-r;
  return r;
#else
  return sin(x);
#endif
}
double jswrap_math_cos(double x) {
  return jswrap_math_sin(x + (PI/2));
}

/*JSON{
  "type" : "class",
  "class" : "Math"
}
This is a standard JavaScript class that contains useful Maths routines
*/

// -------------------------------------------------------------------- Math
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "E",
  "generate_full" : "2.718281828459045",
  "return" : ["float","The value of E - 2.718281828459045"]
}
```
Math.E // returns 2.718
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "PI",
  "generate_full" : "PI",
  "return" : ["float","The value of PI - 3.141592653589793"]
}
```
Math.PI // returns 3.1416
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "LN2",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "0.6931471805599453",
  "return" : ["float","The natural logarithm of 2 - 0.6931471805599453"]
}
```
Math.LN2 // returns 0.6931
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "LN10",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "2.302585092994046",
  "return" : ["float","The natural logarithm of 10 - 2.302585092994046"]
}
```
Math.LN10 // returns 2.3026
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "LOG2E",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "1.4426950408889634",
  "return" : ["float","The base 2 logarithm of e - 1.4426950408889634"]
}
```
Math.LOG2E // returns 1.4427
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "LOG10E",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "0.4342944819032518",
  "return" : ["float","The base 10 logarithm of e - 0.4342944819032518"]
}
```
Math.LOG10E // returns 0.4343
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "SQRT2",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "1.4142135623730951",
  "return" : ["float","The square root of 2 - 1.4142135623730951"]
}
```
Math.SQRT2 // returns 1.4142
```
*/
/*JSON{
  "type" : "staticproperty",
  "class" : "Math",
  "name" : "SQRT1_2",
  "ifndef" : "SAVE_ON_FLASH",
  "generate_full" : "0.7071067811865476",
  "return" : ["float","The square root of 1/2 - 0.7071067811865476"]
}
```
Math.SQRT1_2 // returns 0.7071
```
*/


/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "abs",
  "generate" : "fabs",
  "params" : [
    ["x","float","A floating point value"]
  ],
  "return" : ["float","The absolute value of x (eg, ```Math.abs(2)==2```, but also ```Math.abs(-2)==2```)"]
}
```
Math.abs(-5) // returns 5
```
*/
/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "acos",
  "generate_full" : "(PI/2) - jswrap_math_asin(x)",
  "params" : [
    ["x","float","The value to get the arc cosine of"]
  ],
  "return" : ["float","The arc cosine of x, between 0 and PI"]
}
```
Math.acos(0) // returns 1.5708 (PI/2)
Math.acos(1) // returns 0
```
*/
/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "asin",
  "generate" : "jswrap_math_asin",
  "params" : [
    ["x","float","The value to get the arc sine of"]
  ],
  "return" : ["float","The arc sine of x, between -PI/2 and PI/2"]
}
```
Math.asin(1) // returns 1.5708 (PI/2)
Math.asin(0) // returns 0
```
*/
JsVarFloat jswrap_math_asin(JsVarFloat x) {
  return jswrap_math_atan(x / jswrap_math_sqrt(1-x*x));
}
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "atan",
  "generate" : "jswrap_math_atan",
  "params" : [
    ["x","float","The value to get the arc tangent of"]
  ],
  "return" : ["float","The arc tangent of x, between -PI/2 and PI/2"]
}
```
Math.atan(1) // returns 0.7854 (PI/4)
```
*/
double jswrap_math_atan(double x) {
#ifdef SAVE_ON_FLASH_MATH
  /* To save on flash, do our own atan function that's slower/nastier
   * but is smaller! */
  // exploit symmetry - we're only accurate when x is small
  bool negate = false;
  bool offset = false;
  if (x<0) {
    x = -x;
    negate = true;
  }
  if (x>1) {
    x = 1/x;
    offset = true;
  }
  /* The series converges very slowly as x approaches 1 (atan(1) was out by 0.012)
   * so above tan(PI/8) use atan(x) = PI/4 + atan((x-1)/(x+1)), which keeps |x|<=tan(PI/8) */
  bool quarter = x > 0.41421356237309503;
  if (quarter) x = (x-1)/(x+1);

  // Taylor series expansion of 'atan'
  double r = x; // running total
  double x2 = x*x; // precalculate x^2
  double xpow = x; // running power
  unsigned int i;
  for (i=1;i<20;i++) {
    xpow = xpow*x2;
    double term = xpow / ((i*2)+1);
    if (i&1) r-=term; else r+=term;
  }
  // symmetry
  if (quarter) r+=PI/4;
  if (offset) r=(PI/2)-r;
  if (negate) r=-r;
  return r;
#else
  return atan(x);
#endif
}

/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH",
  "class" : "Math",
  "name" : "atan2",
  "generate" : "jswrap_math_atan2",
  "params" : [
    ["y","float","The Y-part of the angle to get the arc tangent of"],
    ["x","float","The X-part of the angle to get the arc tangent of"]
  ],
  "return" : ["float","The arc-tangent of Y/X, between -PI and PI"]
}
```
Math.atan2(1, 1) // returns 0.7854 (PI/4)
Math.atan2(1, 0)*180/Math.PI // returns 90
```
*/
double jswrap_math_atan2(double y, double x) {
#ifdef SAVE_ON_FLASH_MATH
  if (x>0) return jswrap_math_atan(y/x);
  if (x<0) {
    if (y>=0) return jswrap_math_atan(y/x)+PI;
    else return jswrap_math_atan(y/x)-PI;
  } else if (x==0) {
    if (y>0) return PI/2;
    else if (y<0) return -PI/2;
    else return y; // atan2(0,0) is 0 (or -0 for atan2(-0,0)), and NaN if y is NaN
  } else return NAN; // x is NaN
#else
  return atan2(y, x);
#endif
}

/* we use sin here, not cos, to try and save a bit of code space */
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "cos",
  "generate" : "jswrap_math_cos",
  "params" : [
    ["theta","float","The angle to get the cosine of"]
  ],
  "return" : ["float","The cosine of theta"]
}
```
Math.cos(0) // returns 1
Math.cos(Math.PI) // returns -1
```
*/

double jswrap_math_mod(double x, double y) {
  double a, b;
  const double c = x;

  if (!isfinite(x) || isnan(y) || y==0)
    return NAN;
  if (y==INFINITY)  return x;

  if (0 > c) {
    x = -x;
  }
  if (0 > y) {
    y = -y;
  }
  if (y != 0 && DBL_MAX >= y && DBL_MAX >= x) {
    while (x >= y) {
      a = x / 2;
      b = y;
      while (a >= b) {
        b *= 2;
      }
      x -= b;
    }
  } else {
    x = 0;
  }
  return 0 > c ? -x : x;
}

double jswrap_math_pow(double x, double y) {
  double p;
  /* quick hack for raising to a small integer power.
   * exp/log aren't accurate and are relatively slow, so
   * it's probably better to bash through small integer
   * powers in a stupid way. */
  int yi = (int)y;
  if (yi>=0 && yi<10 && yi==y) {
    if (yi==0) return 1.0;
    p = x;
    while (yi>1) {
      p *= x;
      yi--;
    }
    return p;
  }

  /* do proper floating point pow. Not as accurate as a
   * proper pow implementation but this saves a *lot*
   * of flash */
  if (x < 0 && jswrap_math_mod(y, 1) == 0) {
    if (jswrap_math_mod(y, 2) == 0) {
      p = exp(log(-x) * y);
    } else {
      p = -exp(log(-x) * y);
    }
  } else {
    if (x != 0 || 0 >= y) {
      p = exp(log( x) * y);
    } else {
      p = 0;
    }
  }
  return p;
}


/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "pow",
  "generate" : "jswrap_math_pow",
  "params" : [
    ["x","float","The value to raise to the power"],
    ["y","float","The power x should be raised to"]
  ],
  "return" : ["float","x raised to the power y (x^y)"]
}
```
Math.pow(2, 8) // returns 256
Math.pow(9, 0.5) // returns 3
```
*/
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "random",
  "generate_full" : "(JsVarFloat)rand() / (JsVarFloat)((unsigned)RAND_MAX+1)",
  "return" : ["float","A random number X, where `0 <= X < 1`"]
}
```
Math.random() // returns a number between 0 (inclusive) and 1 (exclusive)
Math.floor(Math.random()*6)+1 // a random integer from 1 to 6
```
*/
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "randInt",
  "params" : [
    ["range","int","How big a random number do we want"]
  ],
  "generate_full" : "(range>0) ? (rand() % range) : (rand()^(rand()<<1))",
  "return" : ["int","A random integer"]
}
(Added in 2v25) Returns a random integer `X`, where `0 <= X < range`, or `-2147483648 <= X <= 2147483647` if `range <= 0` or `undefined`

If `range` is supplied, this value is created using `modulo` of a 31 bit integer, so as `val` gets larger (24+ bits)
the values produced will be less randomly distributed, and no values above `0x7FFFFFFF` will ever be returned.

If `val==undefined` or `val<=0` a **32 bit** random number will be returned as an int (`-2147483648` .. `2147483647`).

**Note:** this is not part of the JS spec, but is included in Espruino as it makes a lot of sense on embedded targets

```
Math.randInt(6)+1 // returns a random integer from 1 to 6
```
*/
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "round",
  "generate" : "jswrap_math_round",
  "params" : [
    ["x","float","The value to round"]
  ],
  "return" : ["JsVar","x, rounded to the nearest integer"]
}
```
Math.round(2.4) // returns 2
Math.round(2.5) // returns 3
Math.round(-2.5) // returns -2
```
*/
JsVar *jswrap_math_round(double x) {
  if (!isfinite(x) || isNegativeZero(x)) return jsvNewFromFloat(x);
  double r = floor(x);
  if (x-r >= 0.5) r += 1; // halves round towards +Infinity
  if (r==0 && (x<0))
    return jsvNewFromFloat(-0.0); // pass -0 through
  if (r<-2147483648.0 || r>2147483647.0)
    return jsvNewFromFloat(r);
  return jsvNewFromInteger((JsVarInt)r);
}

/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "sin",
  "generate" : "jswrap_math_sin",
  "params" : [
    ["theta","float","The angle to get the sine of"]
  ],
  "return" : ["float","The sine of theta"]
}
```
Math.sin(Math.PI/2) // returns 1
Math.sin(30*Math.PI/180) // returns 0.5 - convert degrees to radians first
```
*/
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "tan",
  "generate_full" : "jswrap_math_sin(theta) / jswrap_math_sin(theta+(PI/2))",
  "params" : [
    ["theta","float","The angle to get the tangent of"]
  ],
  "return" : ["float","The tangent of theta"]
}
```
Math.tan(Math.PI/4) // returns 1
```
*/ // note - we're trying to avoid having to use cos here

/* we could use the real sqrt - but re-use pow to save on code space */
/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "sqrt",
  "generate" : "jswrap_math_sqrt",
  "params" : [
    ["x","float","The value to take the square root of"]
  ],
  "return" : ["float","The square root of x"]
}
```
Math.sqrt(16) // returns 4
```
*/

double jswrap_math_sqrt(double x) {
  return (x>=0) ? exp(log(x) * 0.5) : NAN;
}

/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "ceil",
  "generate" : "ceil",
  "params" : [
    ["x","float","The value to round up"]
  ],
  "return" : ["float","x, rounded upwards to the nearest integer"]
}
```
Math.ceil(1.2) // returns 2
Math.ceil(-1.2) // returns -1
```
*/
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "floor",
  "generate" : "floor",
  "params" : [
    ["x","float","The value to round down"]
  ],
  "return" : ["float","x, rounded downwards to the nearest integer"]
}
```
Math.floor(1.8) // returns 1
Math.floor(-1.2) // returns -2
```
*/

/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "exp",
  "generate" : "exp",
  "params" : [
    ["x","float","The value raise E to the power of"]
  ],
  "return" : ["float","E^x"]
}
```
Math.exp(1) // returns 2.71828 (Math.E)
Math.exp(0) // returns 1
```
*/
/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "log",
  "generate" : "log",
  "params" : [
    ["x","float","The value to take the logarithm (base E) root of"]
  ],
  "return" : ["float","The log (base E) of x"]
}
```
Math.log(Math.E) // returns 1
Math.log(100)/Math.LN10 // returns 2 - log base 10
```
*/

/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH",
  "class" : "Math",
  "name" : "clip",
  "generate" : "jswrap_math_clip",
  "params" : [
    ["x","float","A floating point value to clip"],
    ["min","float","The smallest the value should be"],
    ["max","float","The largest the value should be"]
  ],
  "return" : ["float","The value of x, clipped so as not to be below min or above max."]
}
DEPRECATED - Please use `E.clip()` instead. Clip a number to be between min and
max (inclusive)

```
// Deprecated - use E.clip
Math.clip(5, 0, 3) // returns 3
```
*/
JsVarFloat jswrap_math_clip(JsVarFloat x, JsVarFloat min, JsVarFloat max) {
  if (x<min) x=min;
  if (x>max) x=max;
  return x;
}

/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH",
  "class" : "Math",
  "name" : "wrap",
  "generate" : "wrapAround",
  "params" : [
    ["x","float","A floating point value to wrap"],
    ["max","float","The largest the value should be"]
  ],
  "return" : ["float","The value of x, wrapped so as not to be below 0 or above max."]
}
DEPRECATED - This is not part of standard JavaScript libraries

Wrap a number around if it is less than 0 or greater than or equal to max. For
instance you might do: `Math.wrap(angleInDegrees, 360)`

```
Math.wrap(1, 5); // returns 1
Math.wrap(7.5, 5); // returns 2.5
Math.wrap(-5.5, 5); // returns 4.5
Math.wrap(1, 0.3); // returns 0.1
```
*/

/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "min",
  "generate_full" : "jswrap_math_minmax(args, false)",
  "params" : [
    ["args","JsVarArray","Floating point values to clip"]
  ],
  "return" : ["float","The minimum of the supplied values"]
}
Find the minimum of a series of numbers

```
Math.min(3, 1, 2) // returns 1
Math.min.apply(null, [3,1,2]) // returns 1
```
*/
/*JSON{
  "type" : "staticmethod",
  "class" : "Math",
  "name" : "max",
  "generate_full" : "jswrap_math_minmax(args, true)",
  "params" : [
    ["args","JsVarArray","Floating point values to clip"]
  ],
  "return" : ["float","The maximum of the supplied values"]
}
Find the maximum of a series of numbers

```
Math.max(3, 1, 2) // returns 3
Math.max.apply(null, [3,1,2]) // returns 3
```
*/
JsVarFloat jswrap_math_minmax(JsVar *args, bool isMax) {
  JsVarFloat v = isMax ? -INFINITY : INFINITY;

  JsvObjectIterator it;
  jsvObjectIteratorNew(&it, args);
  while (jsvObjectIteratorHasValue(&it)) {
    JsVarFloat arg = jsvGetFloatAndUnLock(jsvObjectIteratorGetValue(&it));
    if ((isMax && arg > v) || (!isMax && arg < v) || isnan(arg))
      v = arg;
    jsvObjectIteratorNext(&it);
  }
  jsvObjectIteratorFree(&it);

  return v;
}

/*JSON{
  "type" : "staticmethod",
  "ifndef" : "SAVE_ON_FLASH_EXTREME",
  "class" : "Math",
  "name" : "sign",
  "generate" : "jswrap_math_sign",
  "params" : [
    ["x","float","The value to get the sign from"]
  ],
  "return" : ["int","sign on x - -1, 1, or 0"]
}
```
Math.sign(-5) // returns -1
Math.sign(0) // returns 0
Math.sign(3) // returns 1
```
*/
int jswrap_math_sign(double x)
{
  if (x == 0 || isNegativeZero(x))
    return 0;
  return x > 0 ? 1 : -1;
}
