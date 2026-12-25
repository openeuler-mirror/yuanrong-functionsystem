/*
 * Copyright (c) 2022 Huawei Technologies Co., Ltd
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
package functionhandler

import (
	"testing"

	"github.com/stretchr/testify/assert"
)

const (
	testInitializerTimeout = 10
	testPreStopTimeout     = 20
	testHookHandlerCount   = 6
)

func TestBuildHandle(t *testing.T) {
	testCases := []struct {
		name                   string
		kind                   string
		runtime                string
		handler                string
		preStop                string
		initializer            string
		initializerTimeout     int
		preStopTimeout         int
		info                   FunctionHookHandlerInfo
		handlerWantStd         string
		hookHandlerWantNum     int
		extendedHandlerWantNum int
		extendedTimeoutWantNum int
	}{
		{
			name:                   "faas kind",
			runtime:                "python3.8",
			handler:                "handler.myhandler",
			preStop:                "",
			initializer:            "init",
			initializerTimeout:     900,
			kind:                   "faas",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "handler.myhandler",
			hookHandlerWantNum:     6,
			extendedHandlerWantNum: 1,
			extendedTimeoutWantNum: 1,
		},
		{
			name:                   "yrlib kind",
			kind:                   "yrlib",
			runtime:                "python3.8",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "fusion_computation_handler.fusion_computation_handler",
			hookHandlerWantNum:     6,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
		{
			name:                   "actor kind",
			kind:                   "actor",
			runtime:                "python3.8",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "fusion_computation_handler.fusion_computation_handler",
			hookHandlerWantNum:     6,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
		{
			name:                   "posix-runtime-custom kind",
			kind:                   "posix-runtime-custom",
			runtime:                "python3.8",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "",
			hookHandlerWantNum:     0,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
		{
			name:                   "custom kind",
			kind:                   "custom",
			runtime:                "",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "",
			hookHandlerWantNum:     0,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
		{
			name:                   "cpp11 kind",
			kind:                   "yrlib",
			runtime:                "cpp11",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "",
			hookHandlerWantNum:     0,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
		{
			name:                   "actor kind java1.8",
			kind:                   "actor",
			runtime:                "java1.8",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "fusion_computation_handler.fusion_computation_handler",
			hookHandlerWantNum:     6,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
		{
			name:                   "actor kind cpp11",
			kind:                   "actor",
			runtime:                "cpp11",
			handler:                "handler.myhandler",
			info:                   FunctionHookHandlerInfo{},
			handlerWantStd:         "",
			hookHandlerWantNum:     0,
			extendedHandlerWantNum: 0,
			extendedTimeoutWantNum: 0,
		},
	}
	for _, tt := range testCases {
		t.Run(tt.name, func(t *testing.T) {
			mapBuilder := GetBuilder(tt.kind, tt.runtime, tt.handler)
			handler := mapBuilder.Handler()
			assert.Equal(t, tt.handlerWantStd, handler)
			hookHandler := mapBuilder.HookHandler(tt.runtime, tt.info)
			assert.Equal(t, tt.hookHandlerWantNum, len(hookHandler))
			extendedHandler := mapBuilder.ExtendedHandler(tt.initializer, tt.preStop)
			assert.Equal(t, tt.extendedHandlerWantNum, len(extendedHandler))
			extendedTimeout := mapBuilder.ExtendedTimeout(tt.initializerTimeout, tt.preStopTimeout)
			assert.Equal(t, tt.extendedTimeoutWantNum, len(extendedTimeout))
		})
	}
}

func TestActorKindBehavesLikeYrlib(t *testing.T) {
	for _, runtime := range []string{"python3.8", "java1.8", "cpp11"} {
		actor := GetBuilder(Actor, runtime, "handler.myhandler")
		yrlib := GetBuilder(Yrlib, runtime, "handler.myhandler")
		info := FunctionHookHandlerInfo{CallHandler: "custom.call"}
		assert.Equal(t, yrlib.Handler(), actor.Handler(), runtime)
		assert.Equal(t, yrlib.HookHandler(runtime, info), actor.HookHandler(runtime, info), runtime)
		assert.Equal(t, yrlib.ExtendedHandler("init", "preStop"), actor.ExtendedHandler("init", "preStop"), runtime)
		assert.Equal(t,
			yrlib.ExtendedTimeout(testInitializerTimeout, testPreStopTimeout),
			actor.ExtendedTimeout(testInitializerTimeout, testPreStopTimeout), runtime)
	}
}

func TestActorAndYrlibBuildersMatchForAllRuntimes(t *testing.T) {
	runtimes := []string{"cpp11", "python3.8", "python3.9", "python3.11", "java1.8", "java11", "go1.13"}
	infos := []FunctionHookHandlerInfo{
		{},
		{
			InitHandler:       "custom.init",
			CallHandler:       "custom.call",
			CheckpointHandler: "custom.checkpoint",
			RecoverHandler:    "custom.recover",
			ShutdownHandler:   "custom.shutdown",
			SignalHandler:     "custom.signal",
		},
	}
	for _, runtime := range runtimes {
		actor := GetBuilder(Actor, runtime, "handler.myhandler")
		yrlib := GetBuilder(Yrlib, runtime, "handler.myhandler")
		assert.NotNil(t, actor, runtime)
		assert.NotNil(t, yrlib, runtime)
		assert.Equal(t, yrlib.Handler(), actor.Handler(), runtime)
		for _, info := range infos {
			assert.Equal(t, yrlib.HookHandler(runtime, info), actor.HookHandler(runtime, info), runtime)
		}
		assert.Equal(t, yrlib.ExtendedHandler("init", "preStop"), actor.ExtendedHandler("init", "preStop"), runtime)
		assert.Equal(t,
			yrlib.ExtendedTimeout(testInitializerTimeout, testPreStopTimeout),
			actor.ExtendedTimeout(testInitializerTimeout, testPreStopTimeout), runtime)
	}
}

func TestActorKindUsesActorBuilder(t *testing.T) {
	for _, kind := range []string{Actor, Yrlib} {
		builder, ok := GetBuilder(kind, "python3.8", "handler.myhandler").(ActorBuilder)
		assert.True(t, ok, kind)
		assert.Equal(t, "python3.8", builder.runtime, kind)
	}
}

func TestGetBuilderReturnsNilForUnsupportedKind(t *testing.T) {
	for _, kind := range []string{"", "unknown", "Actor", "ACTOR", "yrlib "} {
		assert.Nil(t, GetBuilder(kind, "python3.8", "handler.myhandler"), kind)
	}
}

func TestActorKindHandlerByRuntime(t *testing.T) {
	for _, runtime := range []string{"python3.8", "python3.11", "java1.8", "java11", "go1.13"} {
		builder := GetBuilder(Actor, runtime, "handler.myhandler")
		assert.Equal(t, "fusion_computation_handler.fusion_computation_handler", builder.Handler(), runtime)
	}
	assert.Equal(t, "", GetBuilder(Actor, "cpp11", "handler.myhandler").Handler())
}

func TestActorKindHookHandlerByRuntime(t *testing.T) {
	pythonHookHandler := map[string]string{
		InitHandler:       "yrlib_handler.init",
		CallHandler:       "yrlib_handler.call",
		CheckpointHandler: "yrlib_handler.checkpoint",
		RecoverHandler:    "yrlib_handler.recover",
		ShutdownHandler:   "yrlib_handler.shutdown",
		SignalHandler:     "yrlib_handler.signal",
	}
	javaHookHandler := map[string]string{
		InitHandler:       "org.yuanrong.handler.InitHandler",
		CallHandler:       "org.yuanrong.handler.CallHandler",
		CheckpointHandler: "org.yuanrong.handler.CheckPointHandler",
		RecoverHandler:    "org.yuanrong.handler.RecoverHandler",
		ShutdownHandler:   "org.yuanrong.handler.ShutdownHandler",
		SignalHandler:     "org.yuanrong.handler.SignalHandler",
	}
	testCases := []struct {
		name    string
		runtime string
		want    map[string]string
	}{
		{name: "python3.8", runtime: "python3.8", want: pythonHookHandler},
		{name: "python3.11", runtime: "python3.11", want: pythonHookHandler},
		{name: "go1.13", runtime: "go1.13", want: pythonHookHandler},
		{name: "java1.8", runtime: "java1.8", want: javaHookHandler},
		{name: "java11", runtime: "java11", want: javaHookHandler},
		{name: "cpp11", runtime: "cpp11", want: map[string]string{}},
	}
	for _, tt := range testCases {
		t.Run(tt.name, func(t *testing.T) {
			builder := GetBuilder(Actor, tt.runtime, "handler.myhandler")
			assert.Equal(t, tt.want, builder.HookHandler(tt.runtime, FunctionHookHandlerInfo{}))
		})
	}
}

func TestActorKindCustomHookHandler(t *testing.T) {
	customInfo := FunctionHookHandlerInfo{
		InitHandler:       "custom.init",
		CallHandler:       "custom.call",
		CheckpointHandler: "custom.checkpoint",
		RecoverHandler:    "custom.recover",
		ShutdownHandler:   "custom.shutdown",
		SignalHandler:     "custom.signal",
	}
	customPythonHookHandler := map[string]string{
		InitHandler:       "custom.init",
		CallHandler:       "custom.call",
		CheckpointHandler: "custom.checkpoint",
		RecoverHandler:    "custom.recover",
		ShutdownHandler:   "custom.shutdown",
		SignalHandler:     "custom.signal",
	}
	pythonBuilder := GetBuilder(Actor, "python3.8", "handler.myhandler")
	assert.Equal(t, customPythonHookHandler, pythonBuilder.HookHandler("python3.8", customInfo))

	partialInfo := FunctionHookHandlerInfo{CallHandler: "custom.call"}
	partialPythonHookHandler := pythonBuilder.HookHandler("python3.8", partialInfo)
	assert.Equal(t, "custom.call", partialPythonHookHandler[CallHandler])
	assert.Equal(t, "yrlib_handler.init", partialPythonHookHandler[InitHandler])
	assert.Len(t, partialPythonHookHandler, testHookHandlerCount)

	cppBuilder := GetBuilder(Actor, "cpp11", "handler.myhandler")
	assert.Equal(t, customPythonHookHandler, cppBuilder.HookHandler("cpp11", customInfo))
	assert.Equal(t, map[string]string{}, cppBuilder.HookHandler("cpp11", FunctionHookHandlerInfo{}))
	assert.Equal(t, map[string]string{CallHandler: "custom.call"},
		cppBuilder.HookHandler("cpp11", partialInfo))

	javaBuilder := GetBuilder(Actor, "java1.8", "handler.myhandler")
	javaHookHandler := javaBuilder.HookHandler("java1.8", customInfo)
	assert.Equal(t, "org.yuanrong.handler.InitHandler", javaHookHandler[InitHandler])
	assert.Equal(t, "org.yuanrong.handler.CallHandler", javaHookHandler[CallHandler])
	assert.Len(t, javaHookHandler, testHookHandlerCount)
}

func TestActorKindExtendedHandlerAndTimeoutAreEmpty(t *testing.T) {
	for _, runtime := range []string{"cpp11", "python3.8", "java1.8"} {
		builder := GetBuilder(Actor, runtime, "handler.myhandler")
		assert.Empty(t, builder.ExtendedHandler("init", "preStop"), runtime)
		assert.Empty(t, builder.ExtendedTimeout(testInitializerTimeout, testPreStopTimeout), runtime)
		assert.Empty(t, builder.ExtendedHandler("", ""), runtime)
		assert.Empty(t, builder.ExtendedTimeout(0, 0), runtime)
	}
}
