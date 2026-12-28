    /* Post-stop only. Confirmed STARTED does not imply a launch event arrived. */
    for (unsigned j=1;j<=w.h.serial.issued;j++) {
        const struct life_job *job=&w.life.jobs[j];
        fprintf(f,"LAUNCH %u %u %u %u %u\n",j,(unsigned)job->confirmed,
                job->cutoff,(unsigned)(j<=w.life.current),job->run_turn);
    }
