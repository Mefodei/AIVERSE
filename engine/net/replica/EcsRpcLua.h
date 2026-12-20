#pragma once
#include "EcsRpc.h"
extern "C" {
#include <lua.h>
}

namespace aiverse::net::replica {
namespace rpc_lua {
// The host owns the VM and must retire it before destroying its endpoint.
// No code or function names from the network are evaluated in Lua.
inline std::optional<Json> scalar(lua_State* L,int index) {
    switch (lua_type(L,index)) {
    case LUA_TBOOLEAN: return Json::fromBool(lua_toboolean(L,index)!=0);
    case LUA_TNUMBER: {
        if (lua_isinteger(L,index)) return Json::number(int64_t(lua_tointeger(L,index)));
        double number=lua_tonumber(L,index);
        if (!std::isfinite(number)) return {};
        char buffer[48];
        std::snprintf(buffer,sizeof(buffer),"%.17g",number);
        for (auto& c:buffer) {
            if (!c) break;
            if (c==',') c='.';
        }
        return Json::numberText(buffer);
    }
    case LUA_TSTRING: {
        size_t length=0;
        auto* text=lua_tolstring(L,index,&length);
        if (length>256) return {};
        return Json::string(std::string(text,length));
    }
    default: return {};
    }
}

inline std::optional<Json> argument(lua_State* L) {
    if (!lua_istable(L,3)) return scalar(L,3);
    const auto count=lua_rawlen(L,3);
    if (count<2 || count>4) return {};
    lua_pushnil(L);
    while (lua_next(L,3)) {
        auto key=lua_tointeger(L,-2);
        if (!lua_isinteger(L,-2) || key<1 || key>lua_Integer(count)) {
            lua_pop(L,2);
            return {};
        }
        lua_pop(L,1);
    }
    Json array=Json::array();
    for (size_t i=1;i<=count;++i) {
        lua_rawgeti(L,3,lua_Integer(i));
        auto item=scalar(L,-1);
        lua_pop(L,1);
        if (!item || !item->isNumber()) return {};
        array.push(std::move(*item));
    }
    return array;
}

inline void push(lua_State* L,const Json& value) {
    if (value.isNumber()) {
        auto literal=value.dump(-1);
        if (literal.find_first_of(".eE")==std::string::npos && std::abs(value.toDouble())<=2147483648.)
            lua_pushinteger(L,lua_Integer(value.integer()));
        else lua_pushnumber(L,value.toDouble());
    } else if (value.type()==Json::Type::Bool) lua_pushboolean(L,value.boolean());
    else if (value.isString()) {
        auto s=value.str();
        lua_pushlstring(L,s.data(),s.size());
    } else if (value.isArray()) {
        lua_createtable(L,int(value.size()),0);
        int i=0;
        for (const auto& item:value.items()) { push(L,item);lua_rawseti(L,-2,++i); }
    } else lua_pushnil(L);
}

template<class Host,bool Server> struct Api {
    static Host& host(lua_State* L) { return *static_cast<Host*>(lua_touserdata(L,lua_upvalueindex(1))); }
    static int invoke(lua_State* L) {
        const auto id=lua_tointeger(L,1);
        if (lua_gettop(L)!=3 || !lua_isinteger(L,1) || id<1 || uint64_t(id)>UINT32_MAX ||
            lua_type(L,2)!=LUA_TSTRING || lua_rawlen(L,2)>48) { lua_pushnil(L);return 1; }
        auto value=argument(L);
        if (!value) { lua_pushnil(L);return 1; }
        const std::string name(lua_tostring(L,2),lua_rawlen(L,2));
        if constexpr(Server) lua_pushboolean(L,host(L).emitEvent(ObjectId(id),name,*value));
        else lua_pushinteger(L,host(L).callRpc(ObjectId(id),name,*value));
        return 1;
    }
    static int take(lua_State* L) {
        std::optional<RpcMessage> message;
        if constexpr(Server) {
            const auto slot=lua_tointeger(L,1);
            if (lua_gettop(L)==1 && lua_isinteger(L,1) && slot>0 && slot<=255)
                message=host(L).takeRpc(uint8_t(slot));
        } else if (!lua_gettop(L)) message=host(L).takeRpc();
        if (!message) { lua_pushnil(L);return 1; }
        lua_createtable(L,0,6);
        lua_pushinteger(L,message->request);lua_setfield(L,-2,"request");
        lua_pushinteger(L,message->object);lua_setfield(L,-2,"object");
        lua_pushstring(L,message->name.c_str());lua_setfield(L,-2,"name");
        lua_pushboolean(L,message->accepted);lua_setfield(L,-2,"accepted");
        lua_pushboolean(L,message->event);lua_setfield(L,-2,"event");
        push(L,message->value);lua_setfield(L,-2,"value");
        return 1;
    }
    static void open(lua_State* L,Host& endpoint) {
        lua_createtable(L,0,2);
        lua_pushlightuserdata(L,&endpoint);lua_pushcclosure(L,invoke,1);lua_setfield(L,-2,Server?"emit":"call");
        lua_pushlightuserdata(L,&endpoint);lua_pushcclosure(L,take,1);lua_setfield(L,-2,"take");
        lua_setglobal(L,"rpc");
    }
};
} // namespace rpc_lua

template<class ClientHost> void openRpcClient(lua_State* L,ClientHost& client) {
    rpc_lua::Api<ClientHost,false>::open(L,client);
}
template<class ServerHost> void openRpcServer(lua_State* L,ServerHost& server) {
    rpc_lua::Api<ServerHost,true>::open(L,server);
}
} // namespace aiverse::net::replica
