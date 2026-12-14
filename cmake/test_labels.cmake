# Test layers. Every ctest test gets exactly one label:
#   fast - the default check layer (tools/check_fast.bat, ctest --preset sim-fast):
#          the sim's quick unit tests and combat. Target: about a minute in all.
#   full - everything else: the sim's multi-year worlds, engine, terrain, GPU, Python.
# Run a layer with `ctest -L fast` / `ctest -L full`, one test with `ctest -R <name>`.

# lr_sim_tests cases slower than ~5 s (name substrings, matched like the test
# exe's own filter). They run as the ctest test lr_sim_slow, label full; the
# rest of the suite is lr_sim, label fast. Measured 2026-11-20, RelWithDebInfo.
set(LR_SIM_SLOW_TESTS
        core_world_full_size_is_made_in_seconds   # LR-364: a 1024^2 world, seconds
        core_world_game_world_and_a_dry_village   # LR-364: two game worlds of the core
        lr_vault_cracks_carry_over_a_save         # ~7 s (LR-307: two worlds and a save)
        lr_dig_household_works_its_dig            # two days of a village (LR-308)
        lr_sim_nature_npcs_work_the_land          # ~60 s (LR-201: five days of a village)
        lr_sim_farm_year_closes                   # ~320 s
        lr_sim_farm_harvests_differ_by_the_season # ~20 s
        lr_sim_crafts_chores_run                  # ~13 s
        lr_sim_village_lives_over_two_months      # ~36 s (AL-39)
        lr_sim_realm_lives_three_years            # ~15 s (AL-85)
        lr_sim_ecology_holds_without_people       # AL-82, 3 years of beasts only
        lr_sim_pantheon_worship_feeds_standing    # LR-169, three weeks of worship
        lr_balance_village_sows_and_prays_sanely  # LR-237, four days of a village (~8 s)
        lr_sim_rites_daily_schedules_by_calendar   # LR-171, twelve days of the rites calendar (~5 min)
        lr_stats_unused_skill_fades_used_one_stays # LR-177: ten days of the real world (~11 min)
        lr_sim_taming_wolf_pup_caught_and_fed_becomes_dog # LR-337: days of feeding (~7 s)
        lr_sim_taming_neglected_wild_beast_runs_off       # LR-337: days of neglect (~13 s)
        lr_sim_messengers_letter_delivered                # LR-337: four days of a village (~8 s)
        lr_sim_messengers_intercepted_by_enemy            # LR-337: a week of a village (~14 s)
        lr_hist_realms_grow_states                # LR-299: two 200-year worlds of 18 settlements (~8 s)
        lr_hist_matches_python_reference_all)       # LR-238: six more 200-year worlds against the reference

# Tests in the fast layer; any other test is labelled full.
set(LR_FAST_TESTS lr_sim lr_combat lr_landscape lr_combat_golden lr_floors lr_sim_budget lr_scenarios)

function(lr_add_sim_tests exe)
    set(excludes)
    foreach(t IN LISTS LR_SIM_SLOW_TESTS)
        list(APPEND excludes "--exclude=${t}")
    endforeach()
    add_test(NAME lr_sim COMMAND ${exe} ${excludes})
    add_test(NAME lr_sim_slow COMMAND ${exe} ${LR_SIM_SLOW_TESTS})
    set_tests_properties(lr_sim_slow PROPERTIES TIMEOUT 3600)
endfunction()

function(lr_label_tests)
    get_property(tests DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY TESTS)
    foreach(t IN LISTS tests)
        if(t IN_LIST LR_FAST_TESTS)
            set_property(TEST ${t} APPEND PROPERTY LABELS fast)
        else()
            set_property(TEST ${t} APPEND PROPERTY LABELS full)
        endif()
    endforeach()
endfunction()
