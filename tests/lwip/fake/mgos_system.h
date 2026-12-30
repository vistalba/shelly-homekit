#pragma once
struct mgos_rlock_type;
struct mgos_rlock_type *mgos_rlock_create(void);
void mgos_rlock(struct mgos_rlock_type *l);
void mgos_runlock(struct mgos_rlock_type *l);
