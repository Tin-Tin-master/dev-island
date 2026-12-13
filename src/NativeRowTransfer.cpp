#include "NativeRowTransfer.h"
#include <QMatrix4x4>
#include <cmath>

NativeRowTransfer::~NativeRowTransfer(){detach();}
void NativeRowTransfer::detach(){
    if(m_item && m_attached){
        auto list=m_item->transform();
        QList<QPointer<QQuickTransform>> keep;bool found=false;
        for(qsizetype i=0;i<list.count(&list);++i){auto *value=list.at(&list,i);if(value==this)found=true;else keep.append(value);}
        if(found){list.clear(&list);for(const auto &value:keep)if(value)list.append(&list,value);}
    }
    m_attached=false;
}
void NativeRowTransfer::attach(){if(m_active && m_item && !m_attached){appendToItem(m_item);m_attached=true;}}
void NativeRowTransfer::setItem(QQuickItem *item){if(m_item==item)return;detach();m_item=item;attach();emit itemChanged();}
void NativeRowTransfer::setActive(bool active){if(m_active==active)return;m_active=active;if(active)attach();else detach();emit activeChanged();}
void NativeRowTransfer::setOffset(qreal offset){if(!std::isfinite(offset))offset=0;if(qFuzzyCompare(offset,m_offset))return;m_offset=offset;update();emit offsetChanged();}
void NativeRowTransfer::applyTo(QMatrix4x4 *matrix) const {matrix->translate(0,m_offset);}
