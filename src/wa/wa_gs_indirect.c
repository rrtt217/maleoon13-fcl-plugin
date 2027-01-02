#include "wa_internal.h"
#include "wa_bda_table.h"

/* =========================================================================
 * Bug 2: Indirect buffer memory/shadow tracking & GS indirect draw rewrite
 * ========================================================================= */

static WaMemRec *wa_find_mem_locked(VkDeviceMemory mem) {
    if (!mem) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)mem);
    for (WaMemRec *m = g_waMems[b]; m; m = m->next) {
        if (m->mem == mem) return m;
    }
    return NULL;
}

static WaBufRec *wa_find_buf_locked(VkBuffer buf) {
    if (!buf) return NULL;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) return r;
    }
    return NULL;
}

static const uint8_t *wa_resolve_direct_map_locked(const WaBufRec *b, VkDeviceSize off, VkDeviceSize len) {
    if (!b || !b->mem || len == 0) return NULL;
    if (off > b->size || len > b->size - off) return NULL;
    WaMemRec *m = wa_find_mem_locked(b->mem);
    if (!m || !m->mappedPtr) return NULL;
    if (b->memOffset > UINT64_MAX - off) return NULL;
    VkDeviceSize reqStart = b->memOffset + off;
    if (reqStart > UINT64_MAX - len) return NULL;
    VkDeviceSize reqEnd = reqStart + len;
    if (m->mapOffset > UINT64_MAX - m->mapSize) return NULL;
    VkDeviceSize mapEnd = m->mapOffset + m->mapSize;
    if (reqStart < m->mapOffset || reqEnd > mapEnd) return NULL;
    return (const uint8_t *)m->mappedPtr + (reqStart - m->mapOffset);
}

static const uint8_t *wa_resolve_buf_cpu_locked(const WaBufRec *b, VkDeviceSize off, VkDeviceSize len) {
    if (!b || b->gpuWritten || len == 0) return NULL;
    if (off > b->size || len > b->size - off) return NULL;
    if (b->preferShadow && b->hasShadowValid && b->shadow && off + len <= b->shadowSize) {
        return b->shadow + off;
    }
    const uint8_t *direct = wa_resolve_direct_map_locked(b, off, len);
    if (direct) return direct;
    if (b->hasShadowValid && b->shadow && off + len <= b->shadowSize) {
        return b->shadow + off;
    }
    return NULL;
}

static bool wa_ensure_buf_shadow_locked(WaBufRec *b) {
    if (!b || b->size == 0 || b->size > WA_MAX_IND_SHADOW_BYTES) return false;
    if (b->shadow && b->shadowSize == b->size) return true;
    uint8_t *buf = (uint8_t *)calloc(1, (size_t)b->size);
    if (!buf) return false;
    /* Pre-seed from currently mapped memory if available so partial copies preserve other bytes */
    const uint8_t *direct = wa_resolve_direct_map_locked(b, 0, b->size);
    if (direct) memcpy(buf, direct, (size_t)b->size);
    free(b->shadow);
    b->shadow = buf;
    b->shadowSize = b->size;
    return true;
}

VkDeviceSize wa_lookup_buf_size(VkBuffer buf) {
    if (!buf) return 0;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    VkDeviceSize sz = 0;
    pthread_mutex_lock(&g_waResLock);
    for (WaBufRec *r = g_waBufs[b]; r; r = r->next) {
        if (r->buf == buf) { sz = r->size; break; }
    }
    pthread_mutex_unlock(&g_waResLock);
    return sz;
}

void wa_on_create_buffer(VkDevice dev, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer buf) {
    if (!buf) return;
    WaBufRec *n = (WaBufRec *)calloc(1, sizeof(WaBufRec));
    if (!n) return;
    n->dev = dev;
    n->buf = buf;
    n->size = size;
    n->usage = usage;
    n->isIndirect = (usage & VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT) != 0;
    uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
    pthread_mutex_lock(&g_waResLock);
    n->next = g_waBufs[b];
    g_waBufs[b] = n;
    if (n->isIndirect) __atomic_add_fetch(&g_waIndirectBufCount, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_waResLock);
}

VKAPI_ATTR void VKAPI_CALL wa_DestroyBuffer(VkDevice dev, VkBuffer buf, const VkAllocationCallbacks *a) {
    wa_load_procs(dev);
    if (buf) {
        uint8_t *oldShadow = NULL;
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)buf);
        pthread_mutex_lock(&g_waResLock);
        WaBufRec **pp = &g_waBufs[b];
        while (*pp) {
            if ((*pp)->buf == buf) {
                WaBufRec *t = *pp;
                *pp = t->next;
                if (t->isIndirect) {
                    if (t->mem) {
                        WaMemRec *m = wa_find_mem_locked(t->mem);
                        if (m && m->indirectBindCount > 0) m->indirectBindCount--;
                    }
                    __atomic_sub_fetch(&g_waIndirectBufCount, 1, __ATOMIC_RELEASE);
                }
                oldShadow = t->shadow;
                free(t);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_waResLock);
        free(oldShadow);
    }
    if (g_waProcs.DestroyBuffer) g_waProcs.DestroyBuffer(dev, buf, a);
}

VKAPI_ATTR VkResult VKAPI_CALL wa_AllocateMemory(VkDevice dev, const VkMemoryAllocateInfo *ai,
                                                 const VkAllocationCallbacks *a, VkDeviceMemory *out) {
    wa_load_procs(dev);
    if (!g_waProcs.AllocateMemory) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = wa_bda_allocate_memory(dev, g_waProcs.AllocateMemory, ai, a, out);
    if (r == VK_SUCCESS && ai && out && *out) {
        WaMemRec *m = (WaMemRec *)calloc(1, sizeof(WaMemRec));
        if (m) {
            m->dev = dev;
            m->mem = *out;
            m->size = ai->allocationSize;
            uint32_t b = wa_bucket((uint64_t)(uintptr_t)(*out));
            pthread_mutex_lock(&g_waResLock);
            m->next = g_waMems[b];
            g_waMems[b] = m;
            pthread_mutex_unlock(&g_waResLock);
        }
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL wa_FreeMemory(VkDevice dev, VkDeviceMemory mem, const VkAllocationCallbacks *a) {
    wa_load_procs(dev);
    if (mem) {
        uint32_t b = wa_bucket((uint64_t)(uintptr_t)mem);
        pthread_mutex_lock(&g_waResLock);
        WaMemRec **pp = &g_waMems[b];
        while (*pp) {
            if ((*pp)->mem == mem) {
                WaMemRec *t = *pp;
                *pp = t->next;
                free(t);
                break;
            }
            pp = &(*pp)->next;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    if (g_waProcs.FreeMemory) g_waProcs.FreeMemory(dev, mem, a);
}

VKAPI_ATTR VkResult VKAPI_CALL wa_MapMemory(VkDevice dev, VkDeviceMemory mem, VkDeviceSize offset,
                                            VkDeviceSize size, VkMemoryMapFlags flags, void **ppData) {
    wa_load_procs(dev);
    if (!g_waProcs.MapMemory) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = g_waProcs.MapMemory(dev, mem, offset, size, flags, ppData);
    if (r == VK_SUCCESS && mem && ppData && *ppData) {
        pthread_mutex_lock(&g_waResLock);
        WaMemRec *m = wa_find_mem_locked(mem);
        if (m) {
            m->mappedPtr = *ppData;
            m->mapOffset = offset;
            m->mapSize = (size == VK_WHOLE_SIZE) ? ((m->size >= offset) ? (m->size - offset) : 0) : size;
            if (m->indirectBindCount > 0) {
                for (uint32_t b = 0; b < WA_BUCKETS; b++) {
                    for (WaBufRec *br = g_waBufs[b]; br; br = br->next) {
                        if (br->isIndirect && br->mem == mem) {
                            br->preferShadow = false;
                        }
                    }
                }
            }
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL wa_UnmapMemory(VkDevice dev, VkDeviceMemory mem) {
    wa_load_procs(dev);
    if (mem) {
        pthread_mutex_lock(&g_waResLock);
        WaMemRec *m = wa_find_mem_locked(mem);
        if (m) {
            /* Snapshot any small host-written indirect buffer before unmapping so
             * map->write->unmap->vkCmdDrawIndirect still converts cleanly. */
            if (m->mappedPtr && m->indirectBindCount > 0 &&
                __atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) > 0 &&
                m->mapOffset <= UINT64_MAX - m->mapSize) {
                VkDeviceSize mStart = m->mapOffset;
                VkDeviceSize mEnd = mStart + m->mapSize;
                for (uint32_t b = 0; b < WA_BUCKETS; b++) {
                    for (WaBufRec *br = g_waBufs[b]; br; br = br->next) {
                        if (!br->isIndirect || br->mem != mem || br->gpuWritten || br->preferShadow) continue;
                        if (br->size == 0 || br->size > WA_MAX_IND_SHADOW_BYTES) continue;
                        if (br->memOffset > UINT64_MAX - br->size) continue;
                        VkDeviceSize bStart = br->memOffset;
                        VkDeviceSize bEnd = bStart + br->size;
                        VkDeviceSize ovStart = (bStart > mStart) ? bStart : mStart;
                        VkDeviceSize ovEnd = (bEnd < mEnd) ? bEnd : mEnd;
                        if (ovEnd > ovStart && wa_ensure_buf_shadow_locked(br)) {
                            memcpy(br->shadow + (ovStart - bStart),
                                   (const uint8_t *)m->mappedPtr + (ovStart - mStart),
                                   (size_t)(ovEnd - ovStart));
                            br->hasShadowValid = true;
                        }
                    }
                }
            }
            m->mappedPtr = NULL;
            m->mapOffset = 0;
            m->mapSize = 0;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    if (g_waProcs.UnmapMemory) g_waProcs.UnmapMemory(dev, mem);
}

VKAPI_ATTR VkResult VKAPI_CALL wa_FlushMappedMemoryRanges(VkDevice dev, uint32_t rangeCount,
                                                          const VkMappedMemoryRange *pRanges) {
    wa_load_procs(dev);
    if (!g_waProcs.FlushMappedMemoryRanges) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = g_waProcs.FlushMappedMemoryRanges(dev, rangeCount, pRanges);
    if (r == VK_SUCCESS && rangeCount > 0 && pRanges &&
        __atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_waResLock);
        for (uint32_t i = 0; i < rangeCount; i++) {
            WaMemRec *m = wa_find_mem_locked(pRanges[i].memory);
            if (!m || m->indirectBindCount == 0) continue;
            for (uint32_t b = 0; b < WA_BUCKETS; b++) {
                for (WaBufRec *br = g_waBufs[b]; br; br = br->next) {
                    if (br->isIndirect && br->mem == pRanges[i].memory) {
                        br->preferShadow = false;
                    }
                }
            }
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return r;
}

static void wa_record_bind_buf_mem_locked(VkBuffer buf, VkDeviceMemory mem, VkDeviceSize memOffset) {
    WaBufRec *br = wa_find_buf_locked(buf);
    if (!br) return;
    if (br->isIndirect && br->mem && br->mem != mem) {
        WaMemRec *oldM = wa_find_mem_locked(br->mem);
        if (oldM && oldM->indirectBindCount > 0) oldM->indirectBindCount--;
    }
    if (br->isIndirect && mem && br->mem != mem) {
        WaMemRec *newM = wa_find_mem_locked(mem);
        if (newM) newM->indirectBindCount++;
    }
    br->mem = mem;
    br->memOffset = memOffset;
}

VKAPI_ATTR VkResult VKAPI_CALL wa_BindBufferMemory(VkDevice dev, VkBuffer buf,
                                                   VkDeviceMemory mem, VkDeviceSize memOffset) {
    wa_load_procs(dev);
    if (!g_waProcs.BindBufferMemory) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = g_waProcs.BindBufferMemory(dev, buf, mem, memOffset);
    if (r == VK_SUCCESS && buf && mem) {
        pthread_mutex_lock(&g_waResLock);
        wa_record_bind_buf_mem_locked(buf, mem, memOffset);
        pthread_mutex_unlock(&g_waResLock);
        wa_bda_on_bind_buffer_memory(dev, buf);
    }
    return r;
}

VKAPI_ATTR VkResult VKAPI_CALL wa_BindBufferMemory2(VkDevice dev, uint32_t bindInfoCount,
                                                    const VkBindBufferMemoryInfo *pBindInfos) {
    wa_load_procs(dev);
    if (!g_waProcs.BindBufferMemory2) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = g_waProcs.BindBufferMemory2(dev, bindInfoCount, pBindInfos);
    if (r == VK_SUCCESS && bindInfoCount > 0 && pBindInfos) {
        pthread_mutex_lock(&g_waResLock);
        for (uint32_t i = 0; i < bindInfoCount; i++) {
            if (pBindInfos[i].buffer && pBindInfos[i].memory) {
                wa_record_bind_buf_mem_locked(pBindInfos[i].buffer, pBindInfos[i].memory,
                                              pBindInfos[i].memoryOffset);
            }
        }
        pthread_mutex_unlock(&g_waResLock);
        for (uint32_t i = 0; i < bindInfoCount; i++) {
            if (pBindInfos[i].buffer && pBindInfos[i].memory) {
                wa_bda_on_bind_buffer_memory(dev, pBindInfos[i].buffer);
            }
        }
    }
    return r;
}

static void wa_record_ind_copy(VkBuffer srcBuf, VkBuffer dstBuf, uint32_t regionCount,
                               const VkBufferCopy *r1, const VkBufferCopy2 *r2) {
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0) return;
    if (!dstBuf || regionCount == 0 || (!r1 && !r2)) return;

    pthread_mutex_lock(&g_waResLock);
    WaBufRec *dst = wa_find_buf_locked(dstBuf);
    if (!dst || !dst->isIndirect) {
        pthread_mutex_unlock(&g_waResLock);
        return;
    }
    WaBufRec *src = wa_find_buf_locked(srcBuf);
    bool canShadow = (!dst->boundAsStorage && src != NULL &&
                      dst->size > 0 && dst->size <= WA_MAX_IND_SHADOW_BYTES);
    if (canShadow) {
        for (uint32_t i = 0; i < regionCount; i++) {
            VkDeviceSize sOff = r1 ? r1[i].srcOffset : r2[i].srcOffset;
            VkDeviceSize dOff = r1 ? r1[i].dstOffset : r2[i].dstOffset;
            VkDeviceSize sz   = r1 ? r1[i].size      : r2[i].size;
            if (sz == 0) continue;
            if (dOff > dst->size || sz > dst->size - dOff ||
                !wa_resolve_buf_cpu_locked(src, sOff, sz)) {
                canShadow = false;
                break;
            }
        }
    }
    if (canShadow && wa_ensure_buf_shadow_locked(dst)) {
        for (uint32_t i = 0; i < regionCount; i++) {
            VkDeviceSize sOff = r1 ? r1[i].srcOffset : r2[i].srcOffset;
            VkDeviceSize dOff = r1 ? r1[i].dstOffset : r2[i].dstOffset;
            VkDeviceSize sz   = r1 ? r1[i].size      : r2[i].size;
            if (sz == 0) continue;
            const uint8_t *sp = wa_resolve_buf_cpu_locked(src, sOff, sz);
            if (sp) {
                if (src == dst) memmove(dst->shadow + dOff, sp, (size_t)sz);
                else memcpy(dst->shadow + dOff, sp, (size_t)sz);
            }
        }
        dst->preferShadow = true;
        dst->hasShadowValid = true;
        dst->gpuWritten = false;
    } else {
        dst->gpuWritten = true;
        dst->hasShadowValid = false;
    }
    pthread_mutex_unlock(&g_waResLock);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdCopyBuffer(VkCommandBuffer cb, VkBuffer srcBuf, VkBuffer dstBuf,
                                            uint32_t regionCount, const VkBufferCopy *pRegions) {
    if (!g_waProcs.CmdCopyBuffer) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (g_waProcs.CmdCopyBuffer) g_waProcs.CmdCopyBuffer(cb, srcBuf, dstBuf, regionCount, pRegions);
    wa_record_ind_copy(srcBuf, dstBuf, regionCount, pRegions, NULL);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdCopyBuffer2(VkCommandBuffer cb, const VkCopyBufferInfo2 *pInfo) {
    if (!g_waProcs.CmdCopyBuffer2) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (g_waProcs.CmdCopyBuffer2) g_waProcs.CmdCopyBuffer2(cb, pInfo);
    if (pInfo) {
        wa_record_ind_copy(pInfo->srcBuffer, pInfo->dstBuffer, pInfo->regionCount, NULL, pInfo->pRegions);
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdUpdateBuffer(VkCommandBuffer cb, VkBuffer dstBuf,
                                              VkDeviceSize dstOffset, VkDeviceSize dataSize,
                                              const void *pData) {
    if (!g_waProcs.CmdUpdateBuffer) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (g_waProcs.CmdUpdateBuffer) g_waProcs.CmdUpdateBuffer(cb, dstBuf, dstOffset, dataSize, pData);
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0 || !dstBuf) return;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *dst = wa_find_buf_locked(dstBuf);
    if (dst && dst->isIndirect) {
        if (!dst->boundAsStorage && pData && dataSize > 0 &&
            dst->size <= WA_MAX_IND_SHADOW_BYTES &&
            dstOffset <= dst->size && dataSize <= dst->size - dstOffset &&
            wa_ensure_buf_shadow_locked(dst)) {
            memcpy(dst->shadow + dstOffset, pData, (size_t)dataSize);
            dst->preferShadow = true;
            dst->hasShadowValid = true;
            dst->gpuWritten = false;
        } else {
            dst->gpuWritten = true;
            dst->hasShadowValid = false;
        }
    }
    pthread_mutex_unlock(&g_waResLock);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdFillBuffer(VkCommandBuffer cb, VkBuffer dstBuf,
                                            VkDeviceSize dstOffset, VkDeviceSize size, uint32_t data) {
    if (!g_waProcs.CmdFillBuffer) { VkDevice d = wa_any_dev(); if (d) wa_load_procs(d); }
    if (g_waProcs.CmdFillBuffer) g_waProcs.CmdFillBuffer(cb, dstBuf, dstOffset, size, data);
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0 || !dstBuf) return;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *dst = wa_find_buf_locked(dstBuf);
    if (dst && dst->isIndirect) {
        dst->gpuWritten = true;
        dst->hasShadowValid = false;
    }
    pthread_mutex_unlock(&g_waResLock);
}

void wa_on_write_descriptors(uint32_t writeCount, const VkWriteDescriptorSet *pWrites) {
    if (__atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) == 0) return;
    if (writeCount == 0 || !pWrites) return;
    bool anyStorage = false;
    for (uint32_t i = 0; i < writeCount; i++) {
        VkDescriptorType dt = pWrites[i].descriptorType;
        if ((dt == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
             dt == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) &&
            pWrites[i].pBufferInfo && pWrites[i].descriptorCount > 0) {
            anyStorage = true;
            break;
        }
    }
    if (!anyStorage) return;
    pthread_mutex_lock(&g_waResLock);
    for (uint32_t i = 0; i < writeCount; i++) {
        VkDescriptorType dt = pWrites[i].descriptorType;
        if ((dt != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER &&
             dt != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) ||
            !pWrites[i].pBufferInfo) continue;
        for (uint32_t j = 0; j < pWrites[i].descriptorCount; j++) {
            VkBuffer buf = pWrites[i].pBufferInfo[j].buffer;
            if (!buf) continue;
            WaBufRec *br = wa_find_buf_locked(buf);
            if (br && br->isIndirect) {
                br->boundAsStorage = true;
                br->gpuWritten = true;
                br->hasShadowValid = false;
            }
        }
    }
    pthread_mutex_unlock(&g_waResLock);
}

VKAPI_ATTR void VKAPI_CALL wa_UpdateDescriptorSets(VkDevice dev, uint32_t writeCount,
                                                   const VkWriteDescriptorSet *pWrites,
                                                   uint32_t copyCount, const VkCopyDescriptorSet *pCopies) {
    wa_load_procs(dev);
    wa_on_write_descriptors(writeCount, pWrites);
    wa_bda_on_update_descriptors(dev, writeCount, pWrites, copyCount, pCopies);
    if (g_waProcs.UpdateDescriptorSets) g_waProcs.UpdateDescriptorSets(dev, writeCount, pWrites, copyCount, pCopies);
}

VKAPI_ATTR VkDeviceAddress VKAPI_CALL wa_GetBufferDeviceAddress(VkDevice dev,
                                                                const VkBufferDeviceAddressInfo *pInfo) {
    wa_load_procs(dev);
    if (pInfo && pInfo->buffer && __atomic_load_n(&g_waIndirectBufCount, __ATOMIC_ACQUIRE) > 0) {
        pthread_mutex_lock(&g_waResLock);
        WaBufRec *br = wa_find_buf_locked(pInfo->buffer);
        if (br && br->isIndirect) {
            br->boundAsStorage = true;
            br->gpuWritten = true;
            br->hasShadowValid = false;
        }
        pthread_mutex_unlock(&g_waResLock);
    }
    return g_waProcs.GetBufferDeviceAddress ? g_waProcs.GetBufferDeviceAddress(dev, pInfo) : 0;
}

/* =========================================================================
 * GS Indirect draw conversion / fallback emitters
 * ========================================================================= */

static bool wa_try_emit_gs_indirect_as_direct(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                                              uint32_t drawCount, uint32_t stride, bool indexed) {
    if (drawCount == 0 || drawCount > WA_MAX_IND_DIRECT_DRAWS) return false;
    const VkDeviceSize cmdSize = indexed ? sizeof(VkDrawIndexedIndirectCommand) : sizeof(VkDrawIndirectCommand);
    if (drawCount > 1 && stride < cmdSize) return false;
    if (indexed ? !g_waProcs.CmdDrawIndexed : !g_waProcs.CmdDraw) return false;

    VkDeviceSize totalBytes = cmdSize;
    if (drawCount > 1) {
        uint64_t span = (uint64_t)(drawCount - 1u) * (uint64_t)stride;
        if (span > UINT64_MAX - cmdSize) return false;
        totalBytes = (VkDeviceSize)(span + cmdSize);
    }
    if (offset > UINT64_MAX - totalBytes) return false;

    VkDrawIndexedIndirectCommand stackIdx[256];
    VkDrawIndirectCommand stackDir[256];
    VkDrawIndexedIndirectCommand *idxCmds = stackIdx;
    VkDrawIndirectCommand *dirCmds = stackDir;
    void *heapCmds = NULL;

    if (drawCount > 256u) {
        heapCmds = malloc((size_t)drawCount * (size_t)cmdSize);
        if (!heapCmds) return false;
        idxCmds = (VkDrawIndexedIndirectCommand *)heapCmds;
        dirCmds = (VkDrawIndirectCommand *)heapCmds;
    }

    bool copied = false;
    pthread_mutex_lock(&g_waResLock);
    WaBufRec *br = wa_find_buf_locked(buffer);
    const uint8_t *src = wa_resolve_buf_cpu_locked(br, offset, totalBytes);
    if (src) {
        if (drawCount == 1u || stride == cmdSize) {
            memcpy(indexed ? (void *)idxCmds : (void *)dirCmds, src, (size_t)drawCount * (size_t)cmdSize);
        } else if (indexed) {
            for (uint32_t i = 0; i < drawCount; i++) {
                memcpy(&idxCmds[i], src + (size_t)i * (size_t)stride, sizeof(VkDrawIndexedIndirectCommand));
            }
        } else {
            for (uint32_t i = 0; i < drawCount; i++) {
                memcpy(&dirCmds[i], src + (size_t)i * (size_t)stride, sizeof(VkDrawIndirectCommand));
            }
        }
        copied = true;
    } else {
        static int g_loggedFallback = 0;
        if (!__atomic_exchange_n(&g_loggedFallback, 1, __ATOMIC_RELAXED)) {
            WaMemRec *m = (br && br->mem) ? wa_find_mem_locked(br->mem) : NULL;
            char msg[256];
            int n = snprintf(msg, sizeof(msg),
                "[m13-wa] GS indirect->direct fallback: buf=%p found=%d usage=0x%x mapped=%d shadow=%d/%d gpuW=%d ssbo=%d off=%llu bytes=%llu bsz=%llu\n",
                (void *)buffer, br != NULL, br ? br->usage : 0u,
                (m && m->mappedPtr) ? 1 : 0,
                br ? (int)br->preferShadow : 0, br ? (int)br->hasShadowValid : 0,
                br ? (int)br->gpuWritten : 0, br ? (int)br->boundAsStorage : 0,
                (unsigned long long)offset, (unsigned long long)totalBytes,
                (unsigned long long)(br ? br->size : 0));
            if (n > 0) (void)write(2, msg, (size_t)n);
        }
    }
    pthread_mutex_unlock(&g_waResLock);

    if (!copied) {
        free(heapCmds);
        return false;
    }

    static int g_loggedActive = 0;
    if (!__atomic_exchange_n(&g_loggedActive, 1, __ATOMIC_RELAXED)) {
        const char msg[] = "[m13-wa] GS indirect->direct conversion active (host-written indirect buffer)\n";
        (void)write(2, msg, sizeof(msg) - 1);
    }

    bool emittedAny = false;
    if (indexed) {
        for (uint32_t i = 0; i < drawCount; i++) {
            const VkDrawIndexedIndirectCommand *cmd = &idxCmds[i];
            if (cmd->indexCount == 0 || cmd->instanceCount == 0) continue;
            g_waProcs.CmdDrawIndexed(cb, cmd->indexCount, cmd->instanceCount,
                                     cmd->firstIndex, cmd->vertexOffset, cmd->firstInstance);
            emittedAny = true;
        }
    } else {
        for (uint32_t i = 0; i < drawCount; i++) {
            const VkDrawIndirectCommand *cmd = &dirCmds[i];
            if (cmd->vertexCount == 0 || cmd->instanceCount == 0) continue;
            g_waProcs.CmdDraw(cb, cmd->vertexCount, cmd->instanceCount,
                              cmd->firstVertex, cmd->firstInstance);
            emittedAny = true;
        }
    }
    free(heapCmds);

    if (emittedAny && __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        wa_on_draw(cb, true);
    }
    m13_inc_stat(M13_STAT_GS_IND_DIR);
    return true;
}

void wa_emit_draw_indirect(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                           uint32_t drawCount, uint32_t stride, bool indexed) {
    if (!g_waProcs.CmdDrawIndirect || !g_waProcs.CmdDrawIndexedIndirect ||
        !g_waProcs.CmdDraw || !g_waProcs.CmdDrawIndexed) {
        VkDevice d = wa_any_dev();
        if (d) wa_load_procs(d);
    }

    if (drawCount > 0 && __atomic_load_n(&g_waGsPipeCount, __ATOMIC_ACQUIRE) > 0) {
        WaCb *c = wa_find_cb(cb);
        if (c && c->curPipeHasGs) {
            if (wa_gs_ind_direct_enabled() &&
                !(c->beginFlags & VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT) &&
                wa_try_emit_gs_indirect_as_direct(cb, buffer, offset, drawCount, stride, indexed)) {
                return;
            }
            if (__atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
                wa_on_draw(cb, true);
            }
            if (drawCount > 1 && c->curPipeIsGsNoTs && wa_gs_ind_fix_enabled()) {
                m13_inc_stat(M13_STAT_GS_IND_SPLIT);
                for (uint32_t i = 0; i < drawCount; i++) {
                    VkDeviceSize off = offset + (VkDeviceSize)i * (VkDeviceSize)stride;
                    if (indexed) {
                        if (g_waProcs.CmdDrawIndexedIndirect) g_waProcs.CmdDrawIndexedIndirect(cb, buffer, off, 1, stride);
                    } else {
                        if (g_waProcs.CmdDrawIndirect) g_waProcs.CmdDrawIndirect(cb, buffer, off, 1, stride);
                    }
                }
                return;
            }
            goto emit_raw;
        }
    }

    if (drawCount > 0 && __atomic_load_n(&g_waActiveRiskRpCount, __ATOMIC_ACQUIRE) > 0) {
        wa_on_draw(cb, true);
    }

emit_raw:
    if (indexed) {
        if (g_waProcs.CmdDrawIndexedIndirect) g_waProcs.CmdDrawIndexedIndirect(cb, buffer, offset, drawCount, stride);
    } else {
        if (g_waProcs.CmdDrawIndirect) g_waProcs.CmdDrawIndirect(cb, buffer, offset, drawCount, stride);
    }
}

void wa_emit_draw_indirect_count(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset,
                                 VkBuffer countBuffer, VkDeviceSize countBufferOffset,
                                 uint32_t maxDrawCount, uint32_t stride, bool indexed) {
    if (indexed ? !g_waProcs.CmdDrawIndexedIndirectCount : !g_waProcs.CmdDrawIndirectCount) {
        VkDevice d = wa_any_dev();
        if (d) wa_load_procs(d);
    }
    wa_on_draw(cb, maxDrawCount > 0);
    if (indexed) {
        if (g_waProcs.CmdDrawIndexedIndirectCount) {
            g_waProcs.CmdDrawIndexedIndirectCount(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride);
        }
    } else {
        if (g_waProcs.CmdDrawIndirectCount) {
            g_waProcs.CmdDrawIndirectCount(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride);
        }
    }
}

VKAPI_ATTR void VKAPI_CALL wa_CmdDrawIndirectCount(VkCommandBuffer cb, VkBuffer buffer,
                                                   VkDeviceSize offset, VkBuffer countBuffer,
                                                   VkDeviceSize countBufferOffset,
                                                   uint32_t maxDrawCount, uint32_t stride) {
    wa_prepare_draw(cb);
    wa_emit_draw_indirect_count(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride, false);
}

VKAPI_ATTR void VKAPI_CALL wa_CmdDrawIndexedIndirectCount(VkCommandBuffer cb, VkBuffer buffer,
                                                          VkDeviceSize offset, VkBuffer countBuffer,
                                                          VkDeviceSize countBufferOffset,
                                                          uint32_t maxDrawCount, uint32_t stride) {
    wa_prepare_draw(cb);
    wa_emit_draw_indirect_count(cb, buffer, offset, countBuffer, countBufferOffset, maxDrawCount, stride, true);
}
