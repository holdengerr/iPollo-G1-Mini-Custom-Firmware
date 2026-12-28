            if awaiting_cmd01 then
              -- A prior result can race a new CMD00. Preserve and qualify its
              -- provenance before any ACK; do not call it the pending work's proof.
              local pending_generation=awaiting_cmd01.generation
              local prior=tracked[#tracked-1]
              local result_path=run_dir.."/verify-result.bin"
              file(result_path,frame); append(run_dir.."/cmd04.frames",frame)
              local result_hash=sha(result_path)
              local verified=false; local duplicate=false; local prior_generation=0
              if prior and prior.generation+1==pending_generation and prior.sensor_first and
                 frame:sub(181,182)==prior.sensor_first:sub(5,6) and
                 frame:sub(183,184)==string.char(0,0) then
                verified=validate_result(frame,prior)
                if verified then
                  prior_generation=prior.generation
                  local signature_path=run_dir.."/verify-identity.bin"
                  file(signature_path,frame:sub(5,180))
                  duplicate=seen[sha(signature_path)]==true
                end
              end
              emit({event="prior_cmd04_during_cmd01",monotonic_ns=mono(),
                    awaiting_generation=pending_generation,
                    matched_generation=prior_generation,exact_verified=verified,
                    duplicate=duplicate,cmd04_sha256=result_hash})
              assert(verified and not duplicate,
                     "prior CMD04 during CMD01 wait not uniquely attributable; no ACK")
              local word=witness(boot,"prior_cmd04_ack_gate")
              assert(word==0x4dc30000+prior_generation or
                     prior_ack_pending_marker(word,prior_generation),
                     "prior CMD04 witness not ACK_PENDING for matched generation; no ACK")
              assert(serial:write(ACK)); assert(serial:flush())
              append(run_dir.."/cmd05.frames",ACK)
              emit({event="cmd05_enqueued",monotonic_ns=mono(),
                    acknowledged_generation=prior_generation,
                    awaiting_generation=pending_generation,
                    cmd04_sha256=result_hash,raw_frame_hex=hex(ACK)})
              error("prior CMD04 during CMD01 wait: exact ACK queued; stop before re-dispatch")
            end
