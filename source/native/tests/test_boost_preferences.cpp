#include "boost_preferences.h"
#include <assert.h>
#include <math.h>
#include <string.h>

int main() {
    char path[]="/tmp/boost-preferences.XXXXXX";
    int fd=mkstemp(path);
    assert(fd>=0);
    close(fd);
    const unsigned char legacy[]={'G',1,5,1};
    assert(savePersistentBytes(path,legacy,sizeof legacy));

    BoostPreferences prefs;
    prefs.load(path,9);
    assert(prefs.color==5 && prefs.choice[BOOST_STYLE]==0);
    assert(prefs.units(BD_SPEED)==1 && prefs.units(BD_COOLANT)==1 && prefs.units(BD_OIL)==1);
    prefs.choice[BOOST_PRESSURE]=2;
    prefs.choice[BOOST_SPEED]=0;
    prefs.choice[BOOST_STYLE]=1;
    prefs.choice[BOOST_COOLANT_ALERT]=9;
    prefs.choice[BOOST_OIL_TEMP_ALERT]=1;
    prefs.choice[BOOST_OIL_PRESSURE_ALERT]=4;
    prefs.choice[BOOST_CHIME]=1;
    assert(prefs.save(path));
    BoostPreferences restarted;
    restarted.load(path,9);
    assert(restarted.color==prefs.color && !memcmp(restarted.choice,prefs.choice,sizeof prefs.choice));
    assert(fabs(bd_display_selected(BD_BOOST,14.5037738,restarted.units(BD_BOOST))-100.0)<1e-6);
    assert(fabs(bd_display_selected(BD_SPEED,100,restarted.units(BD_SPEED))-62.1371192)<1e-6);
    assert(bd_display_selected(BD_COOLANT,110,restarted.units(BD_COOLANT))==110);
    assert(!strcmp(bd_unit_selected(BD_OIL,restarted.units(BD_OIL)),"kPa"));
    assert(fabs(bd_display_selected(BD_COOLANT,boostAlertThreshold(0,9),0)-260.0)<1e-6);

    prefs.choice[BOOST_OIL_PRESSURE_ALERT]=12;
    assert(prefs.save(path));
    restarted.load(path,9);
    prefs.choice[BOOST_OIL_PRESSURE_ALERT]=5;
    assert(!memcmp(restarted.choice,prefs.choice,sizeof prefs.choice));
    assert(fabs(bd_display_selected(BD_OIL,boostAlertThreshold(2,5),0)-25.0)<1e-6);

    unsigned char corrupted[3+BOOST_SETTING_COUNT]={'G',2,4};
    corrupted[3]=3;
    assert(savePersistentBytes(path,corrupted,sizeof corrupted));
    restarted.load(path,9);
    assert(restarted.color==prefs.color && !memcmp(restarted.choice,prefs.choice,sizeof prefs.choice));
    unlink(path);

    BoostAlerts alerts;
    bool entered=false;
    assert(!alerts.evaluate(0,true,true,110,105,100,entered) && !entered);
    assert(!alerts.evaluate(0,true,true,110,105,100,entered) && !entered);
    assert(alerts.evaluate(0,true,true,110,105,1500,entered) && entered);
    assert(alerts.evaluate(0,true,true,104,105,3200,entered) && !entered);
    assert(!alerts.evaluate(0,true,false,0,105,0,entered) && !entered);
    assert(alerts.evaluate(0,true,true,110,105,4400,entered) && !entered);
    assert(!alerts.evaluate(0,true,true,102,105,5500,entered) && !entered);
    assert(!alerts.evaluate(2,true,true,0.6,1.0,200,entered) && !entered);
    assert(alerts.evaluate(2,true,true,0.6,1.0,1400,entered) && entered);
    assert(alerts.evaluate(2,true,true,1.1,1.0,2700,entered) && !entered);
    assert(!alerts.evaluate(2,true,true,1.2,1.0,3900,entered) && !entered);

    // v2 files (8 settings) migrate: their rows load unchanged, the IAT and tyre rows are Off.
    {
        char path2[]="/tmp/boost-preferences-v2.XXXXXX";
        int fd2=mkstemp(path2);
        assert(fd2>=0);
        close(fd2);
        const unsigned char v2[3+BOOST_V2_SETTING_COUNT]={'G',2,3, 1,0,1,1,1, 4,2,3};
        assert(savePersistentBytes(path2,v2,sizeof v2));
        BoostPreferences migrated;
        migrated.choice[BOOST_TYRE_LOW_ALERT]=7;   // must be overwritten, not kept
        migrated.load(path2,9);
        assert(migrated.color==3 && migrated.choice[BOOST_PRESSURE]==1 &&
               migrated.choice[BOOST_OIL_PRESSURE_ALERT]==3 && migrated.choice[BOOST_COOLANT_ALERT]==4);
        for (unsigned i=BOOST_V2_SETTING_COUNT;i<BOOST_SETTING_COUNT;++i) assert(migrated.choice[i]==0);
        // v3 round trip keeps the new rows.
        migrated.choice[BOOST_IAT_ALERT]=4;
        migrated.choice[BOOST_TYRE_LOW_ALERT]=6;
        migrated.choice[BOOST_TYRE_HIGH_ALERT]=9;
        migrated.choice[BOOST_TYRE_TEMP_ALERT]=1;
        assert(migrated.save(path2));
        BoostPreferences again;
        again.load(path2,9);
        assert(again.color==3 && !memcmp(again.choice,migrated.choice,sizeof again.choice));
        // A v3 file with an out-of-range new row is refused as a whole.
        unsigned char bad[3+BOOST_SETTING_COUNT];
        memcpy(bad,"G\3\1",3);
        memset(bad+3,0,BOOST_SETTING_COUNT);
        bad[3+BOOST_TYRE_TEMP_ALERT]=10;
        assert(savePersistentBytes(path2,bad,sizeof bad));
        BoostPreferences kept=again;
        kept.load(path2,9);
        assert(kept.color==3 && !memcmp(kept.choice,again.choice,sizeof kept.choice));
        // A v2 header on a v3-length file is refused (length must match the version).
        unsigned char mislabelled[3+BOOST_SETTING_COUNT];
        memset(mislabelled,0,sizeof mislabelled);
        mislabelled[0]='G'; mislabelled[1]=2;
        assert(savePersistentBytes(path2,mislabelled,sizeof mislabelled));
        kept.load(path2,9);
        assert(kept.color==3);
        unlink(path2);
    }

    // Thresholds in the units the driver picks: whole F and whole psi.
    assert(fabs(bd_display_selected(BD_IAT,boostAlertThreshold(ALARM_IAT,1),0)-110.0)<1e-6);
    assert(fabs(bd_display_selected(BD_IAT,boostAlertThreshold(ALARM_IAT,9),0)-190.0)<1e-6);
    assert(boostAlertThreshold(ALARM_TYRE_LOW,1)==20.0 && boostAlertThreshold(ALARM_TYRE_LOW,9)==36.0);
    assert(boostAlertThreshold(ALARM_TYRE_HIGH,1)==34.0 && boostAlertThreshold(ALARM_TYRE_HIGH,9)==50.0);
    assert(fabs(bd_display_selected(BD_IAT,boostAlertThreshold(ALARM_TYRE_TEMP,1),0)-140.0)<1e-6);
    assert(fabs(bd_display_selected(BD_IAT,boostAlertThreshold(ALARM_TYRE_TEMP,9),0)-220.0)<1e-6);
    // Tyre pressure thresholds follow the pressure unit: psi values shown as bar.
    assert(prefs.units(BD_TIRE_FL)==prefs.choice[BOOST_PRESSURE]);
    assert(fabs(bd_display_selected(BD_TIRE_FL,29.0075476,1)-2.0)<1e-6);
    assert(!strcmp(bd_unit_selected(BD_TIRE_RR,0),"psi") && bd_is_tyre(BD_TIRE_RR) && !bd_is_tyre(BD_IAT));

    // Tyre low fires below the floor and clears 1 psi above it; tyre high and IAT fire at or
    // above the limit and clear below it by their margins.
    {
        BoostAlerts tyre;
        bool e=false;
        assert(!tyre.evaluate(ALARM_TYRE_LOW,true,true,25.0,26.0,100,e) && !e);
        assert(tyre.evaluate(ALARM_TYRE_LOW,true,true,25.0,26.0,1400,e) && e);
        assert(tyre.evaluate(ALARM_TYRE_LOW,true,true,26.5,26.0,2000,e) && !e);    // inside margin
        assert(!tyre.evaluate(ALARM_TYRE_LOW,true,true,27.0,26.0,2600,e) && !e);   // recovered
        assert(!tyre.evaluate(ALARM_TYRE_HIGH,true,true,41.0,42.0,100,e));
        assert(!tyre.evaluate(ALARM_TYRE_HIGH,true,true,42.0,42.0,200,e));
        assert(tyre.evaluate(ALARM_TYRE_HIGH,true,true,42.0,42.0,1500,e) && e);
        assert(tyre.evaluate(ALARM_TYRE_HIGH,true,true,41.5,42.0,2000,e));         // inside margin
        assert(!tyre.evaluate(ALARM_TYRE_HIGH,true,true,40.9,42.0,2600,e));
        assert(!tyre.evaluate(ALARM_IAT,true,true,60.0,60.0,100,e));
        assert(tyre.evaluate(ALARM_IAT,true,true,60.0,60.0,1400,e) && e);
        assert(!tyre.evaluate(ALARM_IAT,false,true,90.0,60.0,3000,e) && !e);        // Off resets
        assert(!tyre.evaluate(ALARM_COUNT,true,true,90.0,60.0,3000,e));             // out of range
    }
    puts("BoostDeck preferences, conversions and alert state passed.");
}
