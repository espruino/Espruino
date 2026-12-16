#!/usr/bin/env python3

# This file is part of Espruino, a JavaScript interpreter for Microcontrollers
#
# Copyright (C) 2013 Gordon Williams <gw@pur3.co.uk>
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#
# ----------------------------------------------------------------------------------------
# Scans files for comments of the form /*JSON......*/ and then builds a tree structure of ifs to
# efficiently detect the symbols without using RAM. See common.py for formatting
# ----------------------------------------------------------------------------------------

import subprocess;
import re;
import json;
import sys;
import os;
scriptdir = os.path.dirname(os.path.realpath(__file__))
basedir = scriptdir+"/../"
sys.path.append(basedir+"scripts");
sys.path.append(basedir+"boards");
import importlib;
import common;
from collections import OrderedDict;

if len(sys.argv)<2 or sys.argv[len(sys.argv)-2][:2]!="-B" or sys.argv[len(sys.argv)-1][:2]!="-F":
	print("USAGE: build_jswrapper.py ... -BBOARD -Fwrapperfile.c modulename:path/to/modulesource.js")
	print("")
	print("           -Fwrapperfile.c                     ; include a jswrap file in the build ")
	print("")
	print("           path/to/modulename.js               ; include a JS module called modulename")
	print("           modulename:path/to/modulesource.js  ; include a JS module called modulename")
	print("           _:bootcode                          ; JS code to be executed at boot time")
	print("             ; These can be specified in the JSMODULESOURCES environment variable")
	exit(1)

boardName = sys.argv[len(sys.argv)-2]
boardName = boardName[2:]

wrapperFileName = sys.argv[len(sys.argv)-1]
wrapperFileName = wrapperFileName[2:]

print("BOARD "+boardName)
board = importlib.import_module(boardName)

# Load any JS modules specified on command-line
jsmodules = {}     # JS modules to be included
jsbootcode = False # if set, JS code to be run at boot time
for i in range(1,len(sys.argv)):
  arg = sys.argv[i]
  if arg[0]!="-" and arg[-3:]==".js":
    if arg.find(":")>=0:
      colon = arg.find(":")
      modulename = arg[:colon]
      arg = arg[colon+1:]
    else:
      modulename = arg.rsplit('/',1)[1][:-3]
      if modulename[-4:]==".min": modulename=modulename[:-4]
    print("Loading JS module: "+arg+" -> "+modulename)
    # Can't open(...encoding='latin-1') here because Python will still replace line endings!
    jscode = open(arg, "rb").read().decode(encoding='latin-1').strip()
    if modulename=="_":
      jsbootcode = jscode
    else:
      jsmodules[modulename] = jscode
# ... or in the BOARD.py...
if "jsbootcode" in board.info["build"]:
  jsbootcode = board.info["build"]["jsbootcode"]

# List of argument specifiers (JSWAT...) that have been used
argSpecs = []
# for each argument specifier, the code required
argSpecCalls = []

# ------------------------------------------------------------------------------------------------------

def codeOut(s):
#  print str(s)
  wrapperFile.write(s+"\n");

def FATAL_ERROR(s):
  sys.stderr.write("ERROR: "+s+"\n")
  exit(1)

# ------------------------------------------------------------------------------------------------------

def toArgumentType(argName):
  if argName=="": return "JSWAT_VOID";
  if argName=="JsVar": return "JSWAT_JSVAR";
  if argName=="JsVarArray": return "JSWAT_ARGUMENT_ARRAY";
  if argName=="bool": return "JSWAT_BOOL";
  if argName=="pin": return "JSWAT_PIN";
  if argName=="int32": return "JSWAT_INT32";
  if argName=="int": return "JSWAT_INT32";
  if argName=="float": return "JSWAT_JSVARFLOAT";
  FATAL_ERROR("toArgumentType: Unknown argument name "+argName+"\n")

def toCType(argName):
  if argName=="": return "void";
  if argName=="JsVar": return "JsVar*";
  if argName=="JsVarArray": return "JsVar*";
  if argName=="bool": return "bool";
  if argName=="pin": return "Pin";
  if argName=="int32": return "int";
  if argName=="int": return "JsVarInt";
  if argName=="float": return "JsVarFloat";
  FATAL_ERROR("toCType: Unknown argument name "+argName+"\n")

def toCBox(argName):
  if argName=="JsVar": return "";
  if argName=="bool": return "jsvNewFromBool";
  if argName=="pin": return "jsvNewFromPin";
  if argName=="int32": return "jsvNewFromInteger";
  if argName=="int": return "jsvNewFromInteger";
  if argName=="float": return "jsvNewFromFloat";
  FATAL_ERROR("toCBox: Unknown argument name "+argName+"\n")

def toCUnbox(argName):
  if argName=="JsVar": return "";
  if argName=="bool": return "jsvGetBool";
  if argName=="pin": return "jshGetPinFromVar";
  if argName=="int32": return "jsvGetInteger";
  if argName=="int": return "jsvGetInteger";
  if argName=="float": return "jsvGetFloat";
  FATAL_ERROR("toCUnbox: Unknown argument name "+argName+"\n")


def hasThis(func):
  return func["type"]=="property" or func["type"]=="method"

def getParams(func):
  params = []
  if "params" in func:
    for param in func["params"]:
      params.append(param)
  return params

def getResult(func):
  result = [ "", "Description" ]
  if "return" in func: result = func["return"]
  return result

def getArgumentSpecifier(jsondata):
  if jsondata["type"]=="symboltable": return "JSWAT_SYMBOL_TABLE"
  params = getParams(jsondata)
  result = getResult(jsondata);
  s = [ toArgumentType(result[0]) ]
  if hasThis(jsondata): s.append("JSWAT_THIS_ARG");
  # Either it's a variable/property, in which case we need to execute the native function in order to return the correct info
  if jsondata["type"]=="variable" or common.is_property(jsondata):
    s.append("JSWAT_EXECUTE_IMMEDIATELY")
  # Or it's an object, in which case the native function contains code that creates it - and that must be executed too.
  # It also returns JsVar
  if jsondata["type"]=="object":
    s = [ toArgumentType("JsVar"), "JSWAT_EXECUTE_IMMEDIATELY" ]

  n = 1
  for param in params:
    s.append("("+toArgumentType(param[1])+" << (JSWAT_BITS*"+str(n)+"))");
    n=n+1
  if n>5:
    sys.stderr.write(json.dumps(jsondata, sort_keys=True, indent=2)+"\n")
    FATAL_ERROR("getArgumentSpecifier: Too many arguments to fit in type specifier, Use JsVarArray\n")

  argSpec = " | ".join(s);
  return argSpec

def getCDeclaration(jsondata, name):
  # name could be '(*)' for a C function pointer
  params = getParams(jsondata)
  result = getResult(jsondata);
  s = [ ]
  if hasThis(jsondata): s.append("JsVar*");
  for param in params:
    s.append(toCType(param[1]));
  return toCType(result[0])+" "+name+"("+",".join(s)+")";

# All symbol names are stored in one string, jswSymbolNames, so that names used in more than one
# symbol table (eg 'write' or 'toString') - or that are the end of a longer name - are only stored once.
symbolNames = ""
def symbolOffsetLimit():
  # With ESPR_PACKED_SYMPTR, offsets are only 12 bits so must be <4096 from the start of each table's symbolChars
  return 4096 if "ESPR_PACKED_SYMPTR" in board.defines else 65536

def addSymbolNames(names):
  """Add the names to symbolNames (reusing existing ones where we can).
  Returns (base, [offsets]) where offsets are relative to symbolNames[base]"""
  global symbolNames
  total = sum(len(n)+1 for n in names)
  # choose a base so that even if we have to append every name, all offsets are within the limit
  base = max(0, len(symbolNames) + total - (symbolOffsetLimit()-1))
  offsets = []
  for name in names:
    pos = symbolNames.find(name+"\0", base)
    if pos < 0: # not found - add it to the end
      pos = len(symbolNames)
      symbolNames += name+"\0"
    offsets.append(pos - base)
  return base, offsets

def codeOutSymbolTable(builtin):
  codeName = builtin["name"].replace(".","_")
  builtin["codeName"] = codeName
  for sym in builtin["functions"]:
    if not "symbolName" in sym: sym["symbolName"] = sym["name"]
  # sort by name
  builtin["functions"] = sorted(builtin["functions"], key=lambda n: n["symbolName"]);
  # output tables
  listSymbols = []
  listCharItems = []
  for sym in builtin["functions"]:
    symName = sym["symbolName"];

    if builtin["name"]=="global" and symName in libraries:
      continue # don't include libraries on global namespace
    if "generate" in sym:
      if symName in listCharItems:
        print("ERROR: duplicate symbol "+symName+" in symbol table for jswSymbols_"+codeName)
        exit(1)
      listCharItems.append(symName)
      listSymbols.append(sym)
    else:
      print (codeName + "." + symName+" not included in Symbol Table because no 'generate'")
  base, offsets = addSymbolNames(listCharItems)
  if any(o >= symbolOffsetLimit() for o in offsets):
    print("ERROR: strOffset is too big ("+str(max(offsets))+") for jswSymbols_"+codeName)
    exit(1)
  listSymbols = ["JSWSYMPTR_ENTRY("+", ".join([str(offset), getArgumentSpecifier(sym), "(void*)"+sym["generate"]])+")"
                 for sym, offset in zip(listSymbols, offsets)]
  builtin["symbolTableBase"] = base
  builtin["symbolTableCount"] = str(len(listSymbols));
  codeOut("static const JswSymPtr jswSymbols_"+codeName+"[] FLASH_SECT = {\n  "+",\n  ".join(listSymbols)+"\n};");

#================== to remove JS-definitions given by blacklist==============
def delete_by_indices(lst, indices):
    indices_as_set = set(indices)
    return [ lst[i] for i in range(len(lst)) if i not in indices_as_set ]

def removeBlacklistForWrapper(blacklistfile,datas):
	json_File = open(blacklistfile,'r')
	blacklist = json.load(json_File)
	toremove = []
	for idx,jsondata in enumerate(datas):
		if "class" in jsondata:
			if "name" in jsondata:
				for black in blacklist:
					if jsondata["class"] == black["class"]:
						if(jsondata["name"] == black["name"] or black["name"] == "*"):
							toremove.append(idx)
							print("Removing "+black["class"]+"."+black["name"]+" due to blacklist wildcard")
# extension by jumjum
		else:
			if "name" in jsondata:
				for black in blacklist:
					if black["class"] == "__":
						if jsondata["name"] == black["name"]:
						  toremove.append(idx)
						  print("Removing global."+black["name"]+" due to blacklist wildcard")
		if "type" in jsondata:
			if "class" in jsondata:
				for black in blacklist:
					if jsondata["class"] == black["class"]:
						if black["name"] == "*":
						  toremove.append(idx)
						  print("Removing "+black["class"]+" due to blacklist wildcard")
			if "instanceof" in jsondata:
				for black in blacklist:
					if jsondata["instanceof"] == black["class"]:
						if black["name"] == "*":
						  toremove.append(idx)
						  print("Removing "+black["class"]+" due to blacklist wildcard")

#  end extension by jumjum
	return delete_by_indices( datas, toremove)
# ------------------------------------------------------------------------------------------------------
# ------------------------------------------------------------------------------------------------------
# ------------------------------------------------------------------------------------------------------
# ------------------------------------------------------------------------------------------------------
# ------------------------------------------------------------------------------------------------------
# ------------------------------------------------------------------------------------------------------

jsondatas = common.get_jsondata(is_for_document = False, parseArgs = True, boardObject = board)
if 'BLACKLIST' in os.environ:
	jsondatas = removeBlacklistForWrapper(os.environ['BLACKLIST'],jsondatas)

includes = common.get_includes_from_jsondata(jsondatas)

# Work out what built-in objects we have. Each one gets its own symbol table, and when it's
# referenced from JS a 'native object' is created that points to that table (see jswCreateFromSymbolTable).
#   'global'      - global functions/variables, and a reference to every built-in class
#   'X'           - static methods/properties of class or library X. Also contains 'prototype' (a reference
#                   to 'X.prototype') and X's constructor, which has an empty name so it's always the first item
#   'X.prototype' - methods/properties of instances of class X (and '__proto__' if X inherits from something)
libraries = []
for jsondata in jsondatas:
  if jsondata["type"]=="library":
    print("Found library "+jsondata["class"])
    libraries.append(jsondata["class"])

classes = OrderedDict() # class name -> 'class' JSON (or {} if there isn't one)
for jsondata in jsondatas:
  if "class" in jsondata and not jsondata["class"] in classes:
    classes[jsondata["class"]] = {}
  if jsondata["type"]=="class":
    classes[jsondata["class"]] = jsondata
  if jsondata["type"]=="constructor" and not "return" in jsondata:
    FATAL_ERROR("Constructors MUST return something: "+jsondata["name"]+":"+jsondata["filename"]+"\n");

symbolTables = OrderedDict()
def getSymbolTable(name):
  if not name in symbolTables:
    symbolTables[name] = { "name" : name, "functions" : [] }
  return symbolTables[name]
getSymbolTable("global") # global MUST be the first symbol table

print("Classifying Functions")
for jsondata in jsondatas:
  if not "name" in jsondata: continue
  t = jsondata["type"]
  if t=="constructor":
    jsondata["symbolName"] = "" # empty name, so it's always first in the table
    getSymbolTable(jsondata["class"])["functions"].append(jsondata)
  elif t=="method" or t=="property":
    getSymbolTable(jsondata["class"]+".prototype")["functions"].append(jsondata)
  elif t in ["staticmethod","staticproperty","function","variable","object"]:
    getSymbolTable(jsondata["class"] if "class" in jsondata else "global")["functions"].append(jsondata)

# Functions to return the prototype of classes that others inherit from (eg ArrayBufferView)
prototypeGetters = {}
def addSymbolTableRef(table, name, target):
  getSymbolTable(target)
  table["functions"].append({ "type" : "symboltable", "name" : name, "symbolTable" : target })
for className in classes:
  classData = classes[className]
  if "prototype" in classData:
    parent = classData["prototype"]
    prototypeGetters[parent] = "gen_jswrap_"+parent+"_prototype"
    getSymbolTable(className+".prototype")["functions"].append({
      "type" : "variable", "name" : "__proto__",
      "generate" : prototypeGetters[parent], "return" : [ "JsVar", "" ] })
  table = getSymbolTable(className)
  if className+".prototype" in symbolTables:
    addSymbolTableRef(table, "prototype", className+".prototype")
  if not className in libraries:
    addSymbolTableRef(symbolTables["global"], className, className)
symbolTableNames = list(symbolTables.keys())
for name in symbolTables:
  symbolTables[name]["index"] = symbolTableNames.index(name)
  for sym in symbolTables[name]["functions"]:
    if sym["type"]=="symboltable":
      sym["generate"] = str(symbolTableNames.index(sym["symbolTable"]))

# ------------------------------------------------------------------------------------------------------
#print(json.dumps(tree, sort_keys=True, indent=2))
# ------------------------------------------------------------------------------------------------------

wrapperFile = open(wrapperFileName,'w')

codeOut('// Automatically generated wrapper file ')
codeOut('// Generated by scripts/build_jswrapper.py');
codeOut('');
codeOut('#include "jswrapper.h"');
codeOut('#include "jsnative.h"');
codeOut('#include "jsparse.h"');
for include in includes:
  codeOut('#include "'+include+'"');
codeOut('');
codeOut('');

codeOut('// -----------------------------------------------------------------------------------------');
codeOut('// ----------------------------------------------------------------- AUTO-GENERATED WRAPPERS');
codeOut('// -----------------------------------------------------------------------------------------');
codeOut('');

for jsondata in jsondatas:
  # Include 'inline' C declarations
  if ("generate_full" in jsondata) or (jsondata["type"]=="object"):
    gen_name = "gen_jswrap"
    if "class" in jsondata: gen_name = gen_name + "_" + jsondata["class"];
    gen_name = gen_name + "_" + jsondata["name"];
    jsondata["generate"] = gen_name

    s = [ ]
    if jsondata["type"]=="object":
      jsondata["generate_full"] = "jspNewObject(\""+jsondata["name"]+"\", \""+jsondata["instanceof"]+"\") /* needs JSWAT_EXECUTE_IMMEDIATELY */";
      params = []
      result = ["JsVar"]
    else:
      params = getParams(jsondata)
      result = getResult(jsondata);
      if hasThis(jsondata): s.append("JsVar *parent");
      for param in params:
        s.append(toCType(param[1])+" "+param[0]);

    codeOut("static "+toCType(result[0])+" "+jsondata["generate"]+"("+", ".join(s)+") {");
    if result[0]:
      codeOut("  return "+jsondata["generate_full"]+";");
    else:
      codeOut("  "+jsondata["generate_full"]+";");
    codeOut("}");
    codeOut('');
  # Include JavaScript functions
  if ("generate_js" in jsondata):
    gen_name = "gen_jswrap"
    if "class" in jsondata: gen_name = gen_name + "_" + jsondata["class"];
    gen_name = gen_name + "_" + jsondata["name"];
    jsondata["generate"] = gen_name

    s = [ ]
    params = getParams(jsondata)
    result = getResult(jsondata)
    if hasThis(jsondata): s.append("JsVar *parent")
    for param in params:
      if param[1]!="JsVar": FATAL_ERROR("All arguments to generate_js must be JsVars");
      s.append(toCType(param[1])+" "+param[0]);

    js = "";
    # Can't open(...encoding='latin-1') here because Python will still replace line endings!
    js = open(basedir+jsondata["generate_js"], 'rb').read().decode(encoding='latin-1').strip()
    if not js.endswith("})"):
      print(common.as_c_string(js)+"\n")
      FATAL_ERROR("generate_js function doesn't end in })")

    fnMatch = re.match(r"^\((function|\252)\(([^\)]*)\)( *){", js);

    if fnMatch:
      fnKeyword, fnArgs, fnWhitespace = fnMatch.groups()
      fnCode = js[len(fnKeyword)+len(fnArgs)+4+len(fnWhitespace):-2].strip()
      statement = "jspExecuteJSFunctionCode("+common.as_c_string(fnArgs)+", "+common.as_c_string(fnCode)+", "+str(len(fnCode))
    else:
      print(common.as_c_string(js)+"\n")
      FATAL_ERROR("generate_js function not in the correct format ("+jsondata["generate"]+")")

    if hasThis(jsondata): statement = statement + ", parent"
    else: statement = statement + ", NULL"

    codeOut("static "+toCType(result[0])+" "+jsondata["generate"]+"("+", ".join(s)+") {")
    if len(params):
      codeOut("  JsVar *args[] = {");
      for param in params:
        codeOut("    "+param[0]+",")
      codeOut("  };")
      statement = statement + ","+str(len(params))+", args)"
    else: # no args
      statement = statement + ",0,NULL)"

    if result[0]:
      if result[0]!="JsVar": FATAL_ERROR("All arguments to generate_js must be JsVars");
      codeOut("  return "+statement+";")
    else:
      codeOut("  jsvUnLock("+statement+");")
    codeOut("}");
    codeOut('');

codeOut('// -----------------------------------------------------------------------------------------');
codeOut('// -----------------------------------------------------------------------------------------');
codeOut('// -----------------------------------------------------------------------------------------');
codeOut('');


# In jswBinarySearch we used to use READ_FLASH_UINT16 for sym->strOffset and sym->functionSpec for ESP8266
# (where unaligned reads broke) but despite being packed, the structure JswSymPtr is still always an multiple
# of 2 in length so they will always be halfword aligned.
codeOut("""
// Binary search coded to allow for JswSyms to be in flash on the esp8266 where they require
// word accesses
JsVar *jswBinarySearch(const JswSymList *symbolsPtr, JsVar *parent, const char *name) {
  uint8_t symbolCount = READ_FLASH_UINT8(&symbolsPtr->symbolCount);
  if (!*name) return 0; // the constructor has an empty name - don't let it be found
  int searchMin = 0;
  int searchMax = symbolCount - 1;
  while (searchMin <= searchMax) {
    int idx = (searchMin+searchMax) >> 1;
    const JswSymPtr *sym = &symbolsPtr->symbols[idx];
    int cmp = FLASH_STRCMP(name, &symbolsPtr->symbolChars[JSWSYMPTR_OFFSET(sym)]);
    if (cmp==0) {
      unsigned short functionSpec = READ_FLASH_UINT16(&sym->functionSpec);
      if ((functionSpec & JSWAT_EXECUTE_IMMEDIATELY_MASK) == JSWAT_EXECUTE_IMMEDIATELY)
        return jsnCallFunction(JSWSYMPTR_FUNCTION_PTR(sym), functionSpec, parent, 0, 0);
      if ((functionSpec & JSWAT_EXECUTE_IMMEDIATELY_MASK) == JSWAT_SYMBOL_TABLE)
        return jswCreateFromSymbolTable((int)(size_t)JSWSYMPTR_FUNCTION_PTR(sym));
      return jsvNewNativeFunction(JSWSYMPTR_FUNCTION_PTR(sym), functionSpec);
    } else {
      if (cmp<0) {
        // searchMin is the same
        searchMax = idx-1;
      } else {
        searchMin = idx+1;
        // searchMax is the same
      }
    }
  }
  return 0;
}

""");

codeOut('// -----------------------------------------------------------------------------------------');
codeOut('// -----------------------------------------------------------------------------------------');
codeOut('// -----------------------------------------------------------------------------------------');
codeOut('');
codeOut('');

# For the ESP8266 we want to put the structures into flash, we need a fresh section 'cause the
# .irom.literal section used elsewhere has different readability attributes, sigh
codeOut("#ifdef ESP8266\n#define FLASH_SECT __attribute__((section(\".irom.literal2\"))) __attribute__((aligned(4)))");
codeOut("#else\n#define FLASH_SECT\n#endif\n");

for parent in prototypeGetters:
  codeOut("static JsVar *"+prototypeGetters[parent]+"() {")
  codeOut("  return jspFindPrototypeFor(\""+parent+"\");")
  codeOut("}")
codeOut('')

print("Outputting Symbol Tables")
for name in symbolTables:
  codeOutSymbolTable(symbolTables[name]);
codeOut('');
codeOut('');

# Names of all built-in objects (for jswIsBuiltInObject). jswGetBasicObjectName/jswGetBasicObjectPrototypeName
# return pointers to these too, so each name is only stored once. Normally they are inside jswSymbolNames, but
# on ESP8266 that is in flash which needs aligned reads, so they're stored separately.
builtinObjectNames = []
for jsondata in jsondatas:
  if "class" in jsondata:
    builtinObjectName = jsondata["class"];
    if not builtinObjectName in libraries:
      if not builtinObjectName in builtinObjectNames:
        builtinObjectNames.append(builtinObjectName)
builtinObjectNameOffsets = {}
if "ESP8266" in board.defines:
  builtinObjectNamesVar = "jswBuiltInObjectNames"
  builtinObjectNamesSeparate = ""
  for name in builtinObjectNames:
    builtinObjectNameOffsets[name] = len(builtinObjectNamesSeparate)
    builtinObjectNamesSeparate += name+"\0"
  builtinObjectNamesSeparate = builtinObjectNamesSeparate.replace("\0", "\\0") # escaped as C
  builtinObjectNamesLength = sum(len(n)+1 for n in builtinObjectNames)
else:
  builtinObjectNamesVar = "jswSymbolNames"
  builtinObjectNamesSeparate = None
  for name in builtinObjectNames:
    pos = symbolNames.find(name+"\0")
    if pos < 0:
      pos = len(symbolNames)
      symbolNames += name+"\0"
    builtinObjectNameOffsets[name] = pos
  builtinObjectNamesLength = len(symbolNames)
def builtinObjectNameRef(name):
  """C expression for a pointer to the given name - sharing the copy in builtinObjectNamesVar if possible"""
  if name in builtinObjectNameOffsets:
    return "&"+builtinObjectNamesVar+"["+str(builtinObjectNameOffsets[name])+"]"
  return '"'+name+'"'
# C type big enough to store an offset to a name
builtinObjectNameOffsetType = "unsigned char" if builtinObjectNamesLength<256 else "unsigned short"

# output the strings, possibly with __attribute__ to put them into flash
# NUL -> \0 escape (or \000 if followed by a digit, so the escape isn't extended)
codeOut("FLASH_STR(jswSymbolNames, \"" + re.sub(r'\0(?=[0-7])', r'\\000', symbolNames).replace("\0", "\\0") + "\");")
codeOut('');
# output the symbol table array referencing the above strings
codeOut('const JswSymList jswSymbolTables[] FLASH_SECT = {');
for name in symbolTables:
  builtin = symbolTables[name]
  codeOut("  {"+", ".join(["jswSymbols_"+builtin["codeName"], "&jswSymbolNames["+str(builtin["symbolTableBase"])+"]", builtin["symbolTableCount"]])+"}, // "+str(builtin["index"])+": "+name);
codeOut('};');
codeOut('');
codeOut('');

codeOut("""
JsVar *jswCreateFromSymbolTable(int tableIndex) {
  JsVar *v = jsvNewWithFlags(JSV_OBJECT | JSV_NATIVE);
  if (v) v->varData.nativeObject = (uint16_t)tableIndex;
  return v;
}

const JswSymList *jswGetSymbolListForObject(JsVar *parent) {
  if (jsvIsNativeObject(parent)) return &jswSymbolTables[parent->varData.nativeObject];
  if (jsvIsRoot(parent)) return &jswSymbolTables[0];
  return 0;
}

const JswSymPtr *jswGetConstructor(JsVar *parent) {
  const JswSymList *l = jswGetSymbolListForObject(parent);
  if (!l || !READ_FLASH_UINT8(&l->symbolCount)) return 0;
  const JswSymPtr *sym = &l->symbols[0];
  // The constructor has an empty name, so is always first if it exists
  return READ_FLASH_UINT8(&l->symbolChars[JSWSYMPTR_OFFSET(sym)]) ? 0 : sym;
}

JsVar *jswNewConstructorFunction(JsVar *parent) {
  const JswSymPtr *sym = jswGetConstructor(parent);
  return sym ? jsvNewNativeFunction(JSWSYMPTR_FUNCTION_PTR(sym), READ_FLASH_UINT16(&sym->functionSpec)) : 0;
}

JsVar *jswFindBuiltIn(JsVar *parentInstance, JsVar *parent, const char *name) {
#ifndef ESPR_EMBED
  if (jsvIsRoot(parent)) {
    // Handle pin names - eg D5 (this is hardcoded in build_jsfunctions.py). LED/etc are in jswSymbols_global
    Pin pin = jshGetPinFromString(name);
    if (pin != PIN_UNDEFINED)
      return jsvNewFromPin(pin);
  }
#endif
  const JswSymList *l = jswGetSymbolListForObject(parent);
  if (!l) return 0;
  JsVar *v = jswBinarySearch(l, parentInstance, name);
  /* Built-in objects (eg `String` in global, or `prototype` in `String`) are created on demand. Add them
  to their parent so they keep their identity (and anything that is added to them) */
  if (jsvIsNativeObject(v) && !jsvGetRefs(v)) {
    JsVar *n = jsvAddNamedChild(parent, v, name);
    jsvUnLock(v);
    return n;
  }
  return v;
}
""")

if builtinObjectNamesSeparate:
  codeOut('static const char jswBuiltInObjectNames[] = "'+builtinObjectNamesSeparate+'";')
codeOut('static const '+builtinObjectNameOffsetType+' jswBuiltInObjectNameOffsets[] = { '+
        ", ".join(str(builtinObjectNameOffsets[n]) for n in builtinObjectNames)+' };')
codeOut('bool jswIsBuiltInObject(const char *name) {')
codeOut('  for (unsigned int i=0;i<sizeof(jswBuiltInObjectNameOffsets)/sizeof(jswBuiltInObjectNameOffsets[0]);i++)')
codeOut('    if (strcmp(&'+builtinObjectNamesVar+'[jswBuiltInObjectNameOffsets[i]], name)==0) return true;')
codeOut('  return false;')
codeOut('}')

codeOut('')
codeOut('')


codeOut('JsVar *jswGetBuiltInLibrary(const char *name) {')
for lib in libraries:
  codeOut('  if (strcmp(name, "'+lib+'")==0) return jswCreateFromSymbolTable('+str(symbolTables[lib]["index"])+');');
codeOut('  return 0;')
codeOut('}')

codeOut('')
codeOut('')

objectChecks = {}
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="class":
    if "check" in jsondata:
      objectChecks[jsondata["class"]] = jsondata["check"]

codeOut('/** Given a variable, return the basic object name of it */')
codeOut('const char *jswGetBasicObjectName(JsVar *var) {')
# ArrayBuffer checks of the form 'var->varData.arraybuffer.type==X' are done with a lookup table
arrayBufferTypeCheck = "jsvIsArrayBuffer(var) && var->varData.arraybuffer.type=="
arrayBufferTypes = [] # (type, className)
otherArrayBufferChecks = []
for className in objectChecks.keys():
  check = objectChecks[className]
  if check.startswith(arrayBufferTypeCheck) and className in builtinObjectNameOffsets:
    arrayBufferTypes.append((check[len(arrayBufferTypeCheck):], className))
  elif check.startswith("jsvIsArrayBuffer(var) && "):
    otherArrayBufferChecks.append((check[25:], className))
codeOut('  if (jsvIsArrayBuffer(var)) {')
if arrayBufferTypes:
  codeOut('    static const unsigned char types[] = { '+", ".join(t for t,c in arrayBufferTypes)+' };')
  codeOut('    static const '+builtinObjectNameOffsetType+' names[] = { '+", ".join(str(builtinObjectNameOffsets[c]) for t,c in arrayBufferTypes)+' };')
  codeOut('    for (unsigned int i=0;i<sizeof(types);i++)')
  codeOut('      if (var->varData.arraybuffer.type==types[i]) return &'+builtinObjectNamesVar+'[names[i]];')
for check, className in otherArrayBufferChecks:
  codeOut("    if ("+check+") return "+builtinObjectNameRef(className)+";")
codeOut('  }')
for className in objectChecks.keys():
  if not objectChecks[className].startswith("jsvIsArrayBuffer(var) && "):
    codeOut("  if ("+objectChecks[className]+") return "+builtinObjectNameRef(className)+";")
codeOut('  return 0;')
codeOut('}')

codeOut('')
codeOut('')


codeOut("/** Tasks to run on Idle. Returns true if either one of the tasks returned true (eg. they're doing something and want to avoid sleeping) */")
codeOut('bool jswIdle() {')
codeOut('  bool wasBusy = false;')
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="idle":
    codeOut("  wasBusy |= "+jsondata["generate"]+"();")
codeOut('  return wasBusy;')
codeOut('}')

codeOut('')
codeOut('')

codeOut("/** Tasks to run on Hardware Initialisation (called once at boot time, after jshInit, before jsvInit/etc) */")
codeOut('void jswHWInit() {')
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="hwinit":
    codeOut("  "+jsondata["generate"]+"();")
codeOut('}')

codeOut('')
codeOut('')

codeOut("/** Tasks to run on Initialisation (eg boot/load/reset/after save/etc) */")
codeOut('void jswInit() {')
if jsbootcode!=False:
  codeOut('  jsvUnLock(jspEvaluate('+common.as_c_string(jsbootcode)+', true/*static*/));')
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="init":
    codeOut("  "+jsondata["generate"]+"();")
codeOut('}')

codeOut('')
codeOut('')

codeOut("/** Tasks to run on Deinitialisation (eg before save/reset/etc) */")
codeOut('void jswKill() {')
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="kill":
    codeOut("  "+jsondata["generate"]+"();")
codeOut('}')

codeOut('')
codeOut('')

codeOut("/** When called with an Object, fields are added for each device that is used with estimated power usage in uA (type:'powerusage' in JSON) */")
codeOut('void jswGetPowerUsage(JsVar *devices) {')
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="powerusage":
    codeOut("  "+jsondata["generate"]+"(devices);")
codeOut('}')

codeOut('')
codeOut('')

codeOut("/** Tasks to run when a character is received on a certain event channel. True if handled and shouldn't go to IRQ (type:'EV_SERIAL1/etc' in JSON) */")
codeOut('bool jswOnCharEvent(IOEventFlags channel, char charData) {')
used = False
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]!="EV_CUSTOM" and jsondata["type"].startswith("EV_"):
    codeOut("  if (channel=="+jsondata["type"]+") return "+jsondata["generate"]+"(charData);")
    used = True
if not used:
  codeOut('  NOT_USED(channel);')
  codeOut('  NOT_USED(charData);')
codeOut('  return false;')
codeOut('}')

codeOut("/** When we receive EV_CUSTOM, this is called so any library (eg Waveform) can hook onto it (type:'EV_CUSTOM' in JSON) */")
codeOut('void jswOnCustomEvent(IOEventFlags eventFlags, uint8_t *data, int dataLen) {')
used = False
for jsondata in jsondatas:
  if "type" in jsondata and jsondata["type"]=="EV_CUSTOM":
    codeOut("  "+jsondata["generate"]+"(eventFlags, data, dataLen);")
    used = True
if not used:
  codeOut('  NOT_USED(eventFlags);')
  codeOut('  NOT_USED(data);')
  codeOut('  NOT_USED(dataLen);')
codeOut('}')

codeOut('')
codeOut('')


codeOut('')
codeOut('')

codeOut("/** If we have a built-in module with the given name, return the module's contents - or 0 */")
codeOut('const char *jswGetBuiltInJSLibrary(const char *name) {')
used = False
for modulename in jsmodules:
  codeOut("  if (!strcmp(name,\""+modulename+"\")) return "+common.as_c_string(jsmodules[modulename])+";")
  used = True
if not used:
  codeOut('  NOT_USED(name);')
codeOut('  return 0;')
codeOut('}')

codeOut('')
codeOut('')

codeOut('const char *jswGetBuiltInLibraryNames() {')
librarynames = []
for lib in libraries:
  librarynames.append(lib);
for lib in jsmodules:
  librarynames.append(lib);
codeOut('  return "'+','.join(librarynames)+'";')
codeOut('}')

def writeCallFunctionHackEntry(argSpecs, jsondata):
  argSpec = getArgumentSpecifier(jsondata)
  if not argSpec in argSpecs:
    argSpecs.append(argSpec)
    params = getParams(jsondata)
    result = getResult(jsondata);
    pTypes = []
    pValues = []
    if hasThis(jsondata):
      pTypes.append("JsVar*")
      pValues.append("thisParam")
    cmd = "";
    cmdstart = "";
    cmdend = "";
    n = 0
    for param in params:
      pTypes.append(toCType(param[1]));
      if param[1]=="JsVarArray":
        cmdstart =  "      JsVar *argArray = (paramCount>"+str(n)+")?jsvNewArray(&paramData["+str(n)+"],paramCount-"+str(n)+"):jsvNewEmptyArray();\n";
        pValues.append("argArray");
        cmdend = "      jsvUnLock(argArray);\n\n";
      else:
        pValues.append(toCUnbox(param[1])+"((paramCount>"+str(n)+")?paramData["+str(n)+"]:0)");
      n = n+1

    codeOut("    case "+argSpec+": {");
    codeOut("      JsVar *result = 0;");
    if cmdstart:  codeOut(cmdstart);
    cmd = "(("+toCType(result[0])+"(*)("+",".join(pTypes)+"))function)("+",".join(pValues)+")";
    if result[0]: codeOut("      result = "+toCBox(result[0])+"("+cmd+");");
    else: codeOut("      "+cmd+";");
    if cmdend:  codeOut(cmdend);
    codeOut("      return result;");
    codeOut("    }");

if "USE_CALLFUNCTION_HACK" in board.defines:
  codeOut('// on Emscripten and i386 we cant easily hack around function calls with floats/etc, plus we have enough')
  codeOut('// resources, so just brute-force by handling every call pattern we use in a switch')
  codeOut('JsVar *jswCallFunctionHack(void *function, JsnArgumentType argumentSpecifier, JsVar *thisParam, JsVar **paramData, int paramCount) {')
  codeOut('  switch((int)argumentSpecifier) {')
  #for argSpec in argSpecs:
  #  codeOut('  case '+argSpec+":")
  argSpecs = []
  # Ensure we force-add any entries we need
  writeCallFunctionHackEntry(argSpecs, {'type': 'function', 'name': 'X', 'generate': 'X', 'params': []}) # jswrap_io
  writeCallFunctionHackEntry(argSpecs, {'type': 'method', 'class': 'X', 'name': 'X', 'generate': 'X', 'params': [['1', 'JsVar', '']]}) # jswrap_promise
  writeCallFunctionHackEntry(argSpecs, {'type': 'method', 'class': 'X', 'name': 'X', 'generate': 'X', 'params': [['1', 'JsVar', ''],['2', 'JsVar', '']]}) # jswrap_promise
  writeCallFunctionHackEntry(argSpecs, {'type': 'method', 'class': 'X', 'name': 'X', 'generate': 'X', 'params': [['1', 'JsVar', ''],['2', 'JsVar', ''],['3', 'JsVar', '']]}) # jswrap_promise
  writeCallFunctionHackEntry(argSpecs, {'type': 'method', 'class': 'X', 'name': 'X', 'generate': 'X', 'params': [['1', 'bool', '']]}) # jswrap_pixljs/banglejs
  writeCallFunctionHackEntry(argSpecs, {'type': 'method', 'class': 'X', 'name': 'X', 'generate': 'X', 'params': [['1', 'int', '']]}) # jswrap_banglejs flip fn
  writeCallFunctionHackEntry(argSpecs, {'type': 'function', 'name': 'X', 'generate': 'X', 'params': [['1', 'int', ''],['1', 'int', '']], 'return': ['JsVar','']}) # jswrap_banglejs
  writeCallFunctionHackEntry(argSpecs, {'type': 'function', 'name': 'X', 'generate': 'X', 'params': [['1', 'float', ''],['1', 'float', '']], 'return': ['float','']}) # jswrap_banglejs + jswrap_arraybuffer
  writeCallFunctionHackEntry(argSpecs, {'type': 'function', 'name': 'X', 'generate': 'X', 'params': [['1', 'int', ''],['1', 'int', '']], 'return': ['int','']}) # jswrap_arraybuffer
  for jsondata in jsondatas:
    if "generate" in jsondata:
        writeCallFunctionHackEntry(argSpecs, jsondata)
  #((uint32_t (*)(size_t,size_t,size_t,size_t))function)(argData[0],argData[1],argData[2],argData[3]);
  codeOut('  default: jsExceptionHere(JSET_ERROR,"Unknown argspec %d",argumentSpecifier);')
  codeOut('  }')
  codeOut('  return 0;')
  codeOut('}')

codeOut('')
codeOut('')
