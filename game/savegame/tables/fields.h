/*
 * Copyright (C) 1997-2001 Id Software, Inc.
 * Copyright (C) 2011 Yamagi Burmeister
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 * 02111-1307, USA.
 *
 * =======================================================================
 *
 * Game fields to be saved.
 *
 * =======================================================================
 */

{"classname", FOFS(classname), F_LSTRING},
{"model", FOFS(model), F_LSTRING},
{"spawnflags", FOFS(spawnflags), F_INT},
{"speed", FOFS(speed), F_FLOAT},
{"accel", FOFS(accel), F_FLOAT},
{"decel", FOFS(decel), F_FLOAT},
{"target", FOFS(target), F_LSTRING},
{"targetname", FOFS(targetname), F_LSTRING},
{"pathtarget", FOFS(pathtarget), F_LSTRING},
{"deathtarget", FOFS(deathtarget), F_LSTRING},
{"killtarget", FOFS(killtarget), F_LSTRING},
{"combattarget", FOFS(combattarget), F_LSTRING},
{"message", FOFS(message), F_LSTRING},
{"team", FOFS(team), F_LSTRING},
{"wait", FOFS(wait), F_FLOAT},
{"delay", FOFS(delay), F_FLOAT},
{"random", FOFS(random), F_FLOAT},
{"move_origin", FOFS(move_origin), F_VECTOR},
{"move_angles", FOFS(move_angles), F_VECTOR},
{"style", FOFS(style), F_INT},
{"count", FOFS(count), F_INT},
{"health", FOFS(health), F_INT},
{"sounds", FOFS(sounds), F_INT},
{"light", 0, F_IGNORE},
{"dmg", FOFS(dmg), F_INT},
{"mass", FOFS(mass), F_INT},
{"volume", FOFS(volume), F_FLOAT},
{"attenuation", FOFS(attenuation), F_FLOAT},
{"map", FOFS(map), F_LSTRING},
{"origin", FOFS(s.origin), F_VECTOR},
{"angles", FOFS(s.angles), F_VECTOR},
{"angle", FOFS(s.angles), F_ANGLEHACK},
{"goalentity", FOFS(goalentity), F_EDICT, FFL_NOSPAWN},
{"movetarget", FOFS(movetarget), F_EDICT, FFL_NOSPAWN},
{"enemy", FOFS(enemy), F_EDICT, FFL_NOSPAWN},
{"oldenemy", FOFS(oldenemy), F_EDICT, FFL_NOSPAWN},
{"activator", FOFS(activator), F_EDICT, FFL_NOSPAWN},
{"groundentity", FOFS(groundentity), F_EDICT, FFL_NOSPAWN},
{"teamchain", FOFS(teamchain), F_EDICT, FFL_NOSPAWN},
{"teammaster", FOFS(teammaster), F_EDICT, FFL_NOSPAWN},
{"owner", FOFS(owner), F_EDICT, FFL_NOSPAWN},
{"mynoise", FOFS(mynoise), F_EDICT, FFL_NOSPAWN},
{"mynoise2", FOFS(mynoise2), F_EDICT, FFL_NOSPAWN},
{"target_ent", FOFS(target_ent), F_EDICT, FFL_NOSPAWN},
{"chain", FOFS(chain), F_EDICT, FFL_NOSPAWN},
{"prethink", FOFS(prethink), F_FUNCTION, FFL_NOSPAWN},
{"think", FOFS(think), F_FUNCTION, FFL_NOSPAWN},
{"blocked", FOFS(blocked), F_FUNCTION, FFL_NOSPAWN},
{"touch", FOFS(touch), F_FUNCTION, FFL_NOSPAWN},
{"use", FOFS(use), F_FUNCTION, FFL_NOSPAWN},
{"pain", FOFS(pain), F_FUNCTION, FFL_NOSPAWN},
{"die", FOFS(die), F_FUNCTION, FFL_NOSPAWN},
{"stand", FOFS(monsterinfo.stand), F_FUNCTION, FFL_NOSPAWN},
{"idle", FOFS(monsterinfo.idle), F_FUNCTION, FFL_NOSPAWN},
{"search", FOFS(monsterinfo.search), F_FUNCTION, FFL_NOSPAWN},
{"walk", FOFS(monsterinfo.walk), F_FUNCTION, FFL_NOSPAWN},
{"run", FOFS(monsterinfo.run), F_FUNCTION, FFL_NOSPAWN},
{"dodge", FOFS(monsterinfo.dodge), F_FUNCTION, FFL_NOSPAWN},
{"attack", FOFS(monsterinfo.attack), F_FUNCTION, FFL_NOSPAWN},
{"melee", FOFS(monsterinfo.melee), F_FUNCTION, FFL_NOSPAWN},
{"sight", FOFS(monsterinfo.sight), F_FUNCTION, FFL_NOSPAWN},
{"checkattack", FOFS(monsterinfo.checkattack), F_FUNCTION, FFL_NOSPAWN},
{"currentmove", FOFS(monsterinfo.currentmove), F_MMOVE, FFL_NOSPAWN},
{"endfunc", FOFS(moveinfo.endfunc), F_FUNCTION, FFL_NOSPAWN},
{"lip", STOFS(lip), F_INT, FFL_SPAWNTEMP},
{"skin", STOFS(skin), F_INT, FFL_SPAWNTEMP},
{"skinnum", STOFS(skinnum), F_INT, FFL_SPAWNTEMP},
{"materialtype", STOFS(materialtype), F_LSTRING, FFL_SPAWNTEMP},
{"zangle", STOFS(zangle), F_FLOAT, FFL_SPAWNTEMP},
{"pain_target", STOFS(pain_target), F_LSTRING, FFL_SPAWNTEMP},
{"script", STOFS(script), F_LSTRING, FFL_SPAWNTEMP},
{"moveaction", STOFS(does[0]), F_LSTRING, FFL_SPAWNTEMP},
{"waitaction1", STOFS(does[1]), F_LSTRING, FFL_SPAWNTEMP},
{"waitaction2", STOFS(does[2]), F_LSTRING, FFL_SPAWNTEMP},
{"waitaction3", STOFS(does[3]), F_LSTRING, FFL_SPAWNTEMP},
{"waitaction4", STOFS(does[4]), F_LSTRING, FFL_SPAWNTEMP},
{"waitaction5", STOFS(does[5]), F_LSTRING, FFL_SPAWNTEMP},
{"waitaction6", STOFS(does[6]), F_LSTRING, FFL_SPAWNTEMP},
{"soundname", STOFS(soundname), F_LSTRING, FFL_SPAWNTEMP},
{"musicset", STOFS(musicset), F_LSTRING, FFL_SPAWNTEMP},
{"startmusic", STOFS(startmusic), F_INT, FFL_SPAWNTEMP},
{"noweapons", STOFS(noweapons), F_INT, FFL_SPAWNTEMP},
{"scripttarget", STOFS(scripttarget), F_LSTRING, FFL_SPAWNTEMP},
{"parm1", STOFS(parm[0]), F_LSTRING, FFL_SPAWNTEMP},
{"parm2", STOFS(parm[1]), F_LSTRING, FFL_SPAWNTEMP},
{"parm3", STOFS(parm[2]), F_LSTRING, FFL_SPAWNTEMP},
{"parm4", STOFS(parm[3]), F_LSTRING, FFL_SPAWNTEMP},
{"parm5", STOFS(parm[4]), F_LSTRING, FFL_SPAWNTEMP},
{"color", STOFS(color), F_VECTOR, FFL_SPAWNTEMP},
{"spawn1", STOFS(spawns[0]), F_LSTRING, FFL_SPAWNTEMP},
{"spawn2", STOFS(spawns[1]), F_LSTRING, FFL_SPAWNTEMP},
{"spawn3", STOFS(spawns[2]), F_LSTRING, FFL_SPAWNTEMP},
{"parm6", STOFS(parm[5]), F_LSTRING, FFL_SPAWNTEMP},
{"parm7", STOFS(parm[6]), F_LSTRING, FFL_SPAWNTEMP},
{"parm8", STOFS(parm[7]), F_LSTRING, FFL_SPAWNTEMP},
{"parm9", STOFS(parm[8]), F_LSTRING, FFL_SPAWNTEMP},
{"parm10", STOFS(parm[9]), F_LSTRING, FFL_SPAWNTEMP},
{"time", STOFS(time), F_FLOAT, FFL_SPAWNTEMP},
{"scale", STOFS(scale), F_FLOAT, FFL_SPAWNTEMP},
{"distance", STOFS(distance), F_INT, FFL_SPAWNTEMP},
{"material", STOFS(material), F_INT, FFL_SPAWNTEMP},
{"surfacetype", STOFS(surfacetype), F_INT, FFL_SPAWNTEMP},
{"height", STOFS(height), F_INT, FFL_SPAWNTEMP},
{"noise", STOFS(noise), F_LSTRING, FFL_SPAWNTEMP},
{"pausetime", STOFS(pausetime), F_FLOAT, FFL_SPAWNTEMP},
{"item", STOFS(item), F_LSTRING, FFL_SPAWNTEMP},
{"item", FOFS(item), F_ITEM},
{"gravity", STOFS(gravity), F_LSTRING, FFL_SPAWNTEMP},
{"sky", STOFS(sky), F_LSTRING, FFL_SPAWNTEMP},
{"skyrotate", STOFS(skyrotate), F_FLOAT, FFL_SPAWNTEMP},
{"skyaxis", STOFS(skyaxis), F_VECTOR, FFL_SPAWNTEMP},
{"minyaw", STOFS(minyaw), F_FLOAT, FFL_SPAWNTEMP},
{"maxyaw", STOFS(maxyaw), F_FLOAT, FFL_SPAWNTEMP},
{"minpitch", STOFS(minpitch), F_FLOAT, FFL_SPAWNTEMP},
{"maxpitch", STOFS(maxpitch), F_FLOAT, FFL_SPAWNTEMP},
{"nextmap", STOFS(nextmap), F_LSTRING, FFL_SPAWNTEMP},
{0, 0, 0, 0}
