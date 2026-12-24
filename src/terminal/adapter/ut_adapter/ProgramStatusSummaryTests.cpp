// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include <windows.h>
#include <WexTestClass.h>
#include "../ProgramStatusSummary.hpp"

using namespace WEX::TestExecution;
namespace PS = Microsoft::Console::VirtualTerminal::ProgramStatus;

class ProgramStatusSummaryTests
{
    TEST_CLASS(ProgramStatusSummaryTests);

    static void apply(PS::Store& store, const std::wstring_view body)
    {
        const auto command = PS::Parse(body);
        VERIFY_IS_TRUE(command.has_value());
        store.Apply(command.value());
    }

    TEST_METHOD(EmptyAndCleared)
    {
        PS::Store store;
        VERIFY_IS_TRUE(PS::Summarize(store.GetSnapshot()) == PS::Summary{});
        apply(store, L"state=working:app=claude:progress=5:msg=b2s=");
        apply(store, L"state=clear");
        VERIFY_IS_TRUE(PS::Summarize(store.GetSnapshot()) == PS::Summary{});
    }

    TEST_METHOD(Priority)
    {
        PS::Store store;
        const auto state = [&]() {
            return PS::Summarize(store.GetSnapshot()).state;
        };
        apply(store, L"state=done:id=a");
        VERIFY_IS_TRUE(state() == PS::State::Done);
        apply(store, L"state=error:id=b");
        VERIFY_IS_TRUE(state() == PS::State::Error);
        apply(store, L"state=idle");
        VERIFY_IS_TRUE(state() == PS::State::Error);
        apply(store, L"state=working:id=c");
        VERIFY_IS_TRUE(state() == PS::State::Working);
        apply(store, L"state=blocked:id=d:kind=permission");
        VERIFY_IS_TRUE(state() == PS::State::Blocked);
        store.PromptStarted();
        VERIFY_IS_TRUE(state() == PS::State::Error);
    }

    TEST_METHOD(RootWinsTies)
    {
        PS::Store store;
        apply(store, L"state=done:id=a:msg=YQ==");
        apply(store, L"state=idle");
        VERIFY_IS_TRUE(PS::Summarize(store.GetSnapshot()).state == PS::State::Done);
        apply(store, L"state=done:msg=cm9vdA==");
        VERIFY_IS_TRUE(PS::Summarize(store.GetSnapshot()).message == L"root");
        apply(store, L"state=clear:id=a");
        apply(store, L"state=idle");
        VERIFY_IS_TRUE(PS::Summarize(store.GetSnapshot()).state == PS::State::Idle);
    }

    TEST_METHOD(ProgressMustBeUnambiguous)
    {
        PS::Store store;
        apply(store, L"state=working:id=a:progress=42");
        VERIFY_ARE_EQUAL(42u, PS::Summarize(store.GetSnapshot()).progress);
        apply(store, L"state=done:id=b");
        VERIFY_ARE_EQUAL(42u, PS::Summarize(store.GetSnapshot()).progress);
        apply(store, L"state=working:id=c:progress=65");
        VERIFY_ARE_EQUAL(0u, PS::Summarize(store.GetSnapshot()).progress);
    }

    TEST_METHOD(AppAndMessage)
    {
        PS::Store store;
        apply(store, L"state=idle:app=claude");
        apply(store, L"state=working:id=a:title=SGk=:msg=b2s=");
        auto summary = PS::Summarize(store.GetSnapshot());
        VERIFY_IS_TRUE(summary.app == L"claude");
        VERIFY_IS_TRUE(summary.message == L"ok");
        apply(store, L"state=working:id=a:title=SGk=");
        summary = PS::Summarize(store.GetSnapshot());
        VERIFY_IS_TRUE(summary.message == L"Hi");
    }

    TEST_METHOD(RevisionDistinguishesRepeatedReports)
    {
        PS::Store store;
        apply(store, L"state=done:msg=b2s=");
        const auto first = PS::Summarize(store.GetSnapshot());
        apply(store, L"state=done:msg=b2s=");
        VERIFY_IS_TRUE(first == PS::Summarize(store.GetSnapshot()));
        apply(store, L"state=working");
        apply(store, L"state=done:msg=b2s=");
        VERIFY_IS_FALSE(first == PS::Summarize(store.GetSnapshot()));
    }

    TEST_METHOD(DisplayTextRemovesControlAndBidiCharacters)
    {
        VERIFY_IS_TRUE(PS::DisplayText(L"a\x1b\r\n\t\x7f\x009f\x2028\x2029" L"b") == L"ab");
        VERIFY_IS_TRUE(PS::DisplayText(L"a\x061c\x200e\x200f\x202a\x202b\x202c\x202d\x202e\x2066\x2067\x2068\x2069" L"b") == L"ab");
        // Hebrew text, a zero width joiner and a surrogate pair.
        VERIFY_IS_TRUE(PS::DisplayText(L"\x05d0\x05d1\x200d\xd83d\xde80") == L"\x05d0\x05d1\x200d\xd83d\xde80");

        PS::Store store;
        apply(store, L"state=blocked:msg=4oCuYWJj"); // U+202E followed by "abc"
        VERIFY_IS_TRUE(PS::Summarize(store.GetSnapshot()).message == L"abc");
    }
};
