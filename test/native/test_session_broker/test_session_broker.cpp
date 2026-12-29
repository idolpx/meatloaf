// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// SessionBroker::service(): what it removes, and what it must leave alone when another task takes
// a session back while the pass is out on the network. A fake's keep_alive() runs with no lock
// held, exactly where the firmware loses seconds, so it stands in for that other task.
#include <unity.h>
#include "meat_session.h"

#include <functional>

struct SessionBrokerTestAccess
{
    // service() ignores a call within 1000 ms of the last one; pretend that time has passed.
    static void service()
    {
        SessionBroker::last_keep_alive_check -= std::chrono::milliseconds(1500);
        SessionBroker::service();
    }
    static void setInUse(const std::string &key) { SessionBroker::test_in_use_key = key; }
    static std::string firstKey() { return SessionBroker::session_repo.begin()->first; }
};
using Broker = SessionBrokerTestAccess;

class FakeSession : public MSession
{
public:
    FakeSession(const std::string &key) : MSession(key) { connected = true; }
    bool connect() override
    {
        connects++;
        if (connect_ok) connected = true;
        if (on_connect) on_connect();
        return connect_ok;
    }
    void disconnect() override { disconnects++; connected = false; }
    bool keep_alive() override
    {
        if (on_keep_alive) on_keep_alive();
        if (!keep_alive_ok) connected = false;
        return keep_alive_ok;
    }
    void age(int ms) { last_activity = std::chrono::steady_clock::now() - std::chrono::milliseconds(ms); }
    void setConnected(bool c) { connected = c; }

    bool connect_ok = true, keep_alive_ok = true;
    int connects = 0, disconnects = 0;
    std::function<void()> on_keep_alive, on_connect;
};
using Fake = std::shared_ptr<FakeSession>;

static const char *KEY_A = "a://host:1";
static const char *KEY_B = "b://host:2";

static Fake make(const char *key)
{
    Fake s = std::make_shared<FakeSession>(key);
    SessionBroker::add(key, s);
    s->age(60000); // past the 5 s grace period and the 30 s keep-alive interval
    return s;
}

// In the repo, without touching it as find() does.
static bool inRepo(const Fake &s)
{
    return s.use_count() > 1;
}

// A held session whose keep-alive is due: its keep_alive() does `work` in the middle of the pass.
static Fake makeWorker(std::function<void()> work)
{
    Fake w = make(KEY_B);
    w->hold();
    w->age(60000);
    w->on_keep_alive = work;
    return w;
}

void setUp() { SessionBroker::clear(); Broker::setInUse(""); }
void tearDown() { SessionBroker::clear(); Broker::setInUse(""); }

// ---- nobody touches it: removed in the same pass, as always

static void test_unused_session_is_removed()
{
    Fake a = make(KEY_A);
    Fake w = makeWorker(nullptr);
    Broker::service();
    TEST_ASSERT_FALSE(inRepo(a));
    TEST_ASSERT_EQUAL(1, a->disconnects);
    TEST_ASSERT_TRUE(inRepo(w));
    TEST_ASSERT_EQUAL(1, SessionBroker::count());
}

static void test_unused_session_within_grace_is_kept()
{
    Fake a = make(KEY_A);
    a->age(1000);
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
}

static void test_dead_session_in_use_is_removed()
{
    Fake a = make(KEY_A);
    Broker::setInUse(KEY_A);
    a->setConnected(false);
    a->age(0); // the grace period is only for unused sessions
    Broker::service();
    TEST_ASSERT_FALSE(inRepo(a));
}

static void test_reconnect_failure_is_removed()
{
    Fake a = make(KEY_A);
    Broker::setInUse(KEY_A);
    a->keep_alive_ok = a->connect_ok = false;
    a->on_connect = [&] { a->updateActivity(); }; // its own attempt is not another task's use
    Broker::service();
    TEST_ASSERT_EQUAL(1, a->connects);
    TEST_ASSERT_FALSE(inRepo(a));
}

static void test_reconnected_session_is_kept()
{
    Fake a = make(KEY_A);
    Broker::setInUse(KEY_A);
    a->keep_alive_ok = false;
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
    TEST_ASSERT_EQUAL(0, a->disconnects);
}

static void test_held_session_is_kept_until_let_go()
{
    Fake a = make(KEY_A);
    a->hold();
    a->age(60000);
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
    a->unhold();
    a->age(60000);
    Broker::service();
    TEST_ASSERT_FALSE(inRepo(a));
}

static void test_busy_session_is_kept()
{
    Fake a = make(KEY_A);
    a->acquireIO();
    a->age(60000);
    a->setConnected(false);
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
}

// ---- another task takes it back while the pass is on the network

// A is collected as unused, then `work` happens: A must survive untouched.
static void unusedSurvives(std::function<void(FakeSession &)> work)
{
    Fake a = make(KEY_A);
    Fake w = makeWorker([&] { work(*a); });
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
    TEST_ASSERT_EQUAL(0, a->disconnects);
}

static void test_unused_then_found_is_kept()
{
    unusedSurvives([](FakeSession &) { TEST_ASSERT_NOT_NULL(SessionBroker::find<FakeSession>(KEY_A).get()); });
}

// The touch itself counts, whatever the clock says: with no grace period idle time proves nothing.
static void test_unused_then_found_without_grace_is_kept()
{
    unusedSurvives([](FakeSession &s) { s.setIdleGracePeriod(0); SessionBroker::find<FakeSession>(KEY_A); });
}

static void test_unused_then_busy_is_kept()
{
    unusedSurvives([](FakeSession &s) { s.acquireIO(); s.age(60000); });
}

static void test_unused_then_held_is_kept()
{
    unusedSurvives([](FakeSession &s) { s.hold(); s.age(60000); });
}

static void test_unused_then_entered_by_a_drive_is_kept()
{
    unusedSurvives([](FakeSession &) { Broker::setInUse(KEY_A); });
}

static void test_unused_then_given_a_longer_grace_is_kept()
{
    unusedSurvives([](FakeSession &s) { s.setIdleGracePeriod(180000); });
}

static void test_replaced_session_is_kept()
{
    Fake a = make(KEY_A);
    Fake b;
    Fake w = makeWorker([&] {
        SessionBroker::dispose(KEY_A);
        b = make(KEY_A); // idle and unused as well: only being a different object saves it
    });
    Broker::service();
    TEST_ASSERT_FALSE(inRepo(a));
    TEST_ASSERT_TRUE(inRepo(b));
    TEST_ASSERT_EQUAL(0, b->disconnects);
}

static void test_session_disposed_meanwhile_is_not_disposed_twice()
{
    Fake a = make(KEY_A);
    Fake w = makeWorker([] { SessionBroker::dispose(KEY_A); });
    Broker::service();
    TEST_ASSERT_FALSE(inRepo(a));
    TEST_ASSERT_EQUAL(1, a->disconnects);
}

static void test_dead_then_reconnected_is_kept()
{
    Fake a = make(KEY_A);
    Broker::setInUse(KEY_A);
    a->setConnected(false);
    Fake w = makeWorker([&] { a->setConnected(true); });
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
    TEST_ASSERT_EQUAL(0, a->disconnects);
}

static void test_dead_then_found_is_kept()
{
    Fake a = make(KEY_A);
    Broker::setInUse(KEY_A);
    a->setConnected(false);
    Fake w = makeWorker([] { SessionBroker::find<FakeSession>(KEY_A); }); // about to connect() it
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(a));
}

// The broker's reconnect of the first session fails, then `work` happens to it during the
// second one's keep-alive. Which key comes first is the hash map's choice.
static void reconnectFailedSurvives(std::function<void(FakeSession &)> work)
{
    Fake s[2] = {make(KEY_A), make(KEY_B)};
    for (Fake &f : s) { f->hold(); f->age(60000); }
    Fake &victim = Broker::firstKey() == KEY_A ? s[0] : s[1];
    Fake &worker = Broker::firstKey() == KEY_A ? s[1] : s[0];
    victim->keep_alive_ok = victim->connect_ok = false;
    worker->on_keep_alive = [&] {
        TEST_ASSERT_EQUAL(1, victim->connects);
        work(*victim);
    };
    Broker::service();
    TEST_ASSERT_TRUE(inRepo(victim));
    TEST_ASSERT_EQUAL(0, victim->disconnects);
}

static void test_reconnect_failed_then_reconnected_is_kept()
{
    reconnectFailedSurvives([](FakeSession &s) { s.setConnected(true); });
}

static void test_reconnect_failed_then_found_is_kept()
{
    reconnectFailedSurvives([](FakeSession &s) { SessionBroker::find<FakeSession>(s.getKey()); });
}

static void test_reconnect_failed_then_busy_is_kept()
{
    reconnectFailedSurvives([](FakeSession &s) { s.acquireIO(); });
}

// ---- disposeIfUnused(): the last user gives a session back at once

static void test_dispose_if_unused_removes_it()
{
    Fake a = make(KEY_A);
    a->age(0); // no grace period here
    TEST_ASSERT_TRUE(SessionBroker::disposeIfUnused(a));
    TEST_ASSERT_FALSE(inRepo(a));
    TEST_ASSERT_EQUAL(1, a->disconnects);
    TEST_ASSERT_FALSE(SessionBroker::disposeIfUnused(a)); // no longer there
    TEST_ASSERT_EQUAL(1, a->disconnects);
}

static void disposeIfUnusedKeeps(std::function<void(Fake &)> work)
{
    Fake a = make(KEY_A);
    work(a);
    TEST_ASSERT_FALSE(SessionBroker::disposeIfUnused(a));
    TEST_ASSERT_EQUAL(0, a->disconnects);
    TEST_ASSERT_EQUAL(1, SessionBroker::count());
}

static void test_dispose_if_unused_keeps_one_with_another_owner()
{
    Fake other;
    disposeIfUnusedKeeps([&](Fake &) { other = SessionBroker::find<FakeSession>(KEY_A); });
}

static void test_dispose_if_unused_keeps_a_busy_one()
{
    disposeIfUnusedKeeps([](Fake &a) { a->acquireIO(); });
}

static void test_dispose_if_unused_keeps_a_held_one()
{
    disposeIfUnusedKeeps([](Fake &a) { a->hold(); });
}

static void test_dispose_if_unused_keeps_one_a_drive_is_in()
{
    disposeIfUnusedKeeps([](Fake &) { Broker::setInUse(KEY_A); });
}

static void test_dispose_if_unused_keeps_the_one_that_replaced_it()
{
    Fake a = make(KEY_A);
    SessionBroker::dispose(KEY_A);
    Fake second = a; // two owners again, so only its identity tells
    Fake b = make(KEY_A);
    TEST_ASSERT_FALSE(SessionBroker::disposeIfUnused(a));
    TEST_ASSERT_TRUE(inRepo(b));
    TEST_ASSERT_EQUAL(0, b->disconnects);
}

static void test_remove_takes_it_out_without_disconnecting()
{
    Fake a = make(KEY_A);
    TEST_ASSERT_TRUE(SessionBroker::remove(a));
    TEST_ASSERT_FALSE(SessionBroker::remove(a));
    TEST_ASSERT_EQUAL(0, SessionBroker::count());
    TEST_ASSERT_EQUAL(0, a->disconnects);
}

static void test_remove_keeps_the_one_that_replaced_it()
{
    Fake old = make(KEY_A);
    SessionBroker::remove(old);
    Fake replacement = make(KEY_A);
    TEST_ASSERT_FALSE(SessionBroker::remove(old));
    TEST_ASSERT_TRUE(inRepo(replacement));
}

// Another task can stamp the session between this one reading the clock and reading the stamp.
static void test_idle_time_never_wraps_below_zero()
{
    FakeSession s(KEY_A);
    s.age(-5000);
    TEST_ASSERT_EQUAL_UINT32(0, s.getIdleTime());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_unused_session_is_removed);
    RUN_TEST(test_unused_session_within_grace_is_kept);
    RUN_TEST(test_dead_session_in_use_is_removed);
    RUN_TEST(test_reconnect_failure_is_removed);
    RUN_TEST(test_reconnected_session_is_kept);
    RUN_TEST(test_held_session_is_kept_until_let_go);
    RUN_TEST(test_busy_session_is_kept);
    RUN_TEST(test_unused_then_found_is_kept);
    RUN_TEST(test_unused_then_found_without_grace_is_kept);
    RUN_TEST(test_unused_then_busy_is_kept);
    RUN_TEST(test_unused_then_held_is_kept);
    RUN_TEST(test_unused_then_entered_by_a_drive_is_kept);
    RUN_TEST(test_unused_then_given_a_longer_grace_is_kept);
    RUN_TEST(test_replaced_session_is_kept);
    RUN_TEST(test_session_disposed_meanwhile_is_not_disposed_twice);
    RUN_TEST(test_dead_then_reconnected_is_kept);
    RUN_TEST(test_dead_then_found_is_kept);
    RUN_TEST(test_reconnect_failed_then_reconnected_is_kept);
    RUN_TEST(test_reconnect_failed_then_found_is_kept);
    RUN_TEST(test_reconnect_failed_then_busy_is_kept);
    RUN_TEST(test_dispose_if_unused_removes_it);
    RUN_TEST(test_dispose_if_unused_keeps_one_with_another_owner);
    RUN_TEST(test_dispose_if_unused_keeps_a_busy_one);
    RUN_TEST(test_dispose_if_unused_keeps_a_held_one);
    RUN_TEST(test_dispose_if_unused_keeps_one_a_drive_is_in);
    RUN_TEST(test_dispose_if_unused_keeps_the_one_that_replaced_it);
    RUN_TEST(test_remove_takes_it_out_without_disconnecting);
    RUN_TEST(test_remove_keeps_the_one_that_replaced_it);
    RUN_TEST(test_idle_time_never_wraps_below_zero);
    return UNITY_END();
}
